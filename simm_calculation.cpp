// Similar document detector.
//
// Compares the FIRST document against all the others:
//   1. exact Jaccard similarity (|A ∩ B| / |A ∪ B|) over word k-shingles
//   2. MinHash-style signatures (XOR with random values + bit tables) and a count of collisions
//
// Input : file names, either as command-line arguments or (if none) read from stdin.
// Output: one tab-separated line per document: name, Jaccard, then one value per hash table.

#include <iostream>
#include <vector>
#include <string>
#include <fstream>
#include <cstdlib>
#include <set>
#include <functional>
#include <cmath>
#include <chrono>
#include <ctime>
#include <algorithm>
using namespace std;

#define SHINGLE_SIZE    3            // words per shingle
#define NUM_HASH_TABLES 50           // number of random XOR hash functions / bit tables
#define HASH_RANGE      0x000FFFFF   // size (in bits) of each signature table

int min_set_size;                                  // size of the smallest shingle set
int max_set_size;                                  // size of the largest shingle set
vector<vector<vector<bool> > > signatures;         // [document][hash table][bit]
vector<set<unsigned int> > documents;              // shingle hashes of every document
vector<int> hash_xor_values(NUM_HASH_TABLES);      // random value used by each hash table
vector<float> jaccard_values;                      // Jaccard of document 0 vs document i+1
int num_docs;
vector<string> doc_names;
vector<int> shingle_counts;                        // number of distinct shingles per document

class Timer {
public:
    Timer() : beg_(clock_::now()) {}
    void reset() { beg_ = clock_::now(); }
    double elapsed() const {
        return std::chrono::duration_cast<second_>(clock_::now() - beg_).count();
    }
private:
    typedef std::chrono::high_resolution_clock clock_;
    typedef std::chrono::duration<double, std::ratio<1> > second_;
    std::chrono::time_point<clock_> beg_;
};

// Random number in [0, RAND_MAX].
int random_int() {
    return rand();
}

// Number of positions where both bit vectors are set.
// Used by compare_signatures.
int count_common_bits(const vector<bool>& first, const vector<bool>& second) {
    int common = 0;
    for (size_t i = 0; i < first.size(); i++) {
        if (first[i] && second[i]) common++;
    }
    return common;
}

// Pre : sign1 and sign2 have the same length and width.
// Post: result[i] = number of matching bits between table i of both documents.
void compare_signatures(const vector<vector<bool> >& sign1, const vector<vector<bool> >& sign2,
                        vector<int>& result) {
    for (size_t i = 0; i < sign1.size(); i++) {
        result[i] = count_common_bits(sign1[i], sign2[i]);
    }
}

unsigned int hash_string(const string& s) {
    hash<string> hasher;
    return (unsigned int) hasher(s);
}

// Pre : `path` is a text file, `shingles` is an empty set.
// Post: `shingles` contains the hash of every k-shingle (k consecutive words) of the file,
//       and the min/max set size statistics are updated.
void read_file(const char* path, set<unsigned int>& shingles) {
    ifstream file;
    file.open(path);
    if (!file.is_open()) return;

    string word;
    int picked;
    bool reached_end = false;

    // First pass: shingles starting at word 0 (non overlapping). When the end of the file
    // is reached the stream is rewound to the beginning.
    while (!reached_end) {
        picked = 0;
        string shingle = "";
        while (picked < SHINGLE_SIZE && !reached_end) {
            file >> word;
            if (picked != 0) shingle += " ";
            shingle += word;
            picked++;
            if (file.eof()) {
                file.clear();
                file.seekg(0, ios::beg);
                reached_end = true;
            }
        }
        if (picked == SHINGLE_SIZE) shingles.insert(hash_string(shingle));
    }

    // Remaining passes: the same, but starting at word 1, 2, ..., k-1
    // (so that every possible k-shingle position is covered).
    for (int offset = 1; offset < SHINGLE_SIZE; ++offset) {
        file.clear();
        file.seekg(0, ios::beg);
        for (int j = 0; j < offset; ++j) file >> word;

        while (!file.eof()) {
            string shingle = "";
            picked = 0;
            while (picked < SHINGLE_SIZE) {
                file >> word;
                if (picked != 0) shingle += " ";
                shingle += word;
                picked++;
                // incomplete shingle at the end of the file: mark it so it is discarded
                if (file.eof() && picked < SHINGLE_SIZE) picked += 2 * SHINGLE_SIZE;
            }
            if (picked == SHINGLE_SIZE) shingles.insert(hash_string(shingle));
        }
    }

    if (min_set_size == -1 || min_set_size > (int) shingles.size()) min_set_size = shingles.size();
    if (max_set_size < (int) shingles.size()) max_set_size = shingles.size();
    shingle_counts.push_back(shingles.size());
}

// Pre : a and b are shingle sets.
// Post: returns |a ∩ b|.
float set_intersection_size(const set<unsigned int>& a, const set<unsigned int>& b) {
    const set<unsigned int>& larger = (a.size() > b.size()) ? a : b;
    const set<unsigned int>& smaller = (a.size() > b.size()) ? b : a;
    set<unsigned int> intersection;
    for (set<unsigned int>::const_iterator it = smaller.begin(); it != smaller.end(); ++it) {
        if (larger.count(*it) > 0) intersection.insert(*it);
    }
    return intersection.size();
}

// Pre : a and b are shingle sets.
// Post: returns |a ∪ b|.
float set_union_size(const set<unsigned int>& a, const set<unsigned int>& b) {
    set<unsigned int> union_set(a.begin(), a.end());
    union_set.insert(b.begin(), b.end());
    return union_set.size();
}

// Pre : a and b are shingle sets.
// Post: returns the Jaccard similarity |a ∩ b| / |a ∪ b|.
float jaccard_similarity(const set<unsigned int>& a, const set<unsigned int>& b) {
    float intersection = set_intersection_size(a, b);
    float union_size = set_union_size(a, b);
    return intersection / union_size;
}

// Pre : `a` holds the shingle hashes of a document, `s` is an all-false bit table, `n` is random.
// Post: for every shingle hash h, bit (h XOR n) mod s.size() of `s` is set.
void xor_hash(const set<unsigned int>& a, vector<bool>& s, int n) {
    for (set<unsigned int>::const_iterator it = a.begin(); it != a.end(); ++it) {
        // unsigned arithmetic: with signed ints the modulo could be negative -> out-of-bounds index
        unsigned int value = *it;
        s[(value ^ (unsigned int) n) % s.size()] = true;
    }
}

int main(int argc, char** argv) {
    Timer timer;
    srand(time(NULL));
    min_set_size = -1;
    max_set_size = 0;
    documents = vector<set<unsigned int> >(0);
    doc_names = vector<string>(0);

    // PART 1: read the file names (command line arguments, or stdin if there are none)
    vector<string> inputs;
    if (argc > 1) {
        for (int a = 1; a < argc; ++a) inputs.push_back(argv[a]);
    } else {
        string name;
        while (cin >> name) inputs.push_back(name);
    }

    // Build the shingle set of every document
    for (size_t e = 0; e < inputs.size(); ++e) {
        set<unsigned int> shingles;
        read_file(inputs[e].c_str(), shingles);
        documents.push_back(shingles);
        doc_names.push_back(inputs[e]);
    }
    num_docs = documents.size();
    if (num_docs < 2) {
        cout << "Need at least 2 documents" << endl;
        return 1;
    }
    jaccard_values = vector<float>(num_docs - 1, 0);  // document 0 is compared against all the others

    // PART 2: exact Jaccard similarity (done now because precision would be lost later)
    for (int i = 1; i < num_docs; i++) {
        jaccard_values[i - 1] = jaccard_similarity(documents[0], documents[i]);
    }

    // PART 3: MinHash-like signatures (boolean tables).
    // signatures[document][hash function][bit]
    for (int i = 0; i < NUM_HASH_TABLES; i++) {
        hash_xor_values[i] = random_int();
    }
    signatures = vector<vector<vector<bool> > >(
        num_docs, vector<vector<bool> >(NUM_HASH_TABLES, vector<bool>(HASH_RANGE, false)));
    cout << "signatures size: " << signatures.size() << endl;

    for (int d = 0; d < num_docs; ++d) {
        for (int f = 0; f < NUM_HASH_TABLES; ++f) {
            xor_hash(documents[d], signatures[d][f], hash_xor_values[f]);
        }
    }

    // PART 4: compare document 0 with documents 1..N-1 using the signatures
    vector<vector<int> > similarity_table(num_docs - 1, vector<int>(NUM_HASH_TABLES));
    for (int i = 0; i < num_docs - 1; i++) {
        compare_signatures(signatures[0], signatures[i + 1], similarity_table[i]);
    }

    // PART 5: print the results
    cout << "document" << '\t' << "Jaccard" << '\t';
    for (int i = 0; i < NUM_HASH_TABLES; ++i) cout << "hash" << i << '\t';
    cout << endl;
    for (int i = 0; i < num_docs - 1; i++) {
        cout << doc_names[i + 1] << '\t' << jaccard_values[i] << '\t';
        for (int j = 0; j < NUM_HASH_TABLES; ++j) {
            cout << (float) similarity_table[i][j] /
                    (float) max(shingle_counts[0], shingle_counts[i + 1]) << '\t';
        }
        cout << endl;
    }
    cout << "MIN_SET_SIZE" << '\t' << min_set_size << endl;
    cout << "MAX_SET_SIZE" << '\t' << max_set_size << endl;
    cout << "signature table size (bits)" << '\t' << HASH_RANGE << endl;

    cout << endl;
    cout << "By Jaccard: " << endl;
    for (int i = 0; i < num_docs; ++i) {
        cout << "Document " << doc_names[i] << '\t';
        float jaccard = (i == 0) ? 1 : jaccard_values[i - 1];
        cout << "total shingles " << shingle_counts[i] << " jaccard " << jaccard << endl;
    }
    cout << "time:" << '\t' << timer.elapsed() << endl;
}

