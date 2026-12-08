// Similar document detector: Jaccard on word k-shingles + bitmap MinHash-style signatures.
// Core is string-in / JSON-out so it works both natively and compiled to WebAssembly.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define EXPORT extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define EXPORT extern "C"
#endif

using std::string;
using std::vector;

// Deterministic 32-bit FNV-1a (std::hash differs between platforms/builds).
static uint32_t fnv1a(const string &s) {
    uint32_t h = 2166136261u;
    for (unsigned char c : s) { h ^= c; h *= 16777619u; }
    return h;
}

// All overlapping word k-shingles, hashed and deduplicated.
// A non-empty text with fewer than k words becomes a single shingle.
static std::set<uint32_t> shingles(const string &text, int k) {
    std::istringstream in(text);
    vector<string> words;
    string w;
    while (in >> w) words.push_back(w);
    std::set<uint32_t> out;
    if (words.empty()) return out;
    if ((int)words.size() < k) k = (int)words.size();
    for (size_t i = 0; i + k <= words.size(); ++i) {
        string s = words[i];
        for (int j = 1; j < k; ++j) { s += ' '; s += words[i + j]; }
        out.insert(fnv1a(s));
    }
    return out;
}

static double jaccard(const std::set<uint32_t> &a, const std::set<uint32_t> &b) {
    if (a.empty() && b.empty()) return 0.0;
    size_t inter = 0;
    const auto &small = a.size() < b.size() ? a : b;
    const auto &large = a.size() < b.size() ? b : a;
    for (uint32_t x : small) inter += large.count(x);
    size_t uni = a.size() + b.size() - inter;
    return uni ? (double)inter / (double)uni : 0.0;
}

// One bitmap per hash function: bit (h ^ n) % bits is set for every shingle hash h.
static vector<vector<uint64_t>> signature(const std::set<uint32_t> &sh,
                                          const vector<uint32_t> &xors, uint32_t bits) {
    size_t words = (bits + 63) / 64;
    vector<vector<uint64_t>> sig(xors.size(), vector<uint64_t>(words, 0));
    for (size_t f = 0; f < xors.size(); ++f)
        for (uint32_t h : sh) {
            uint32_t b = (h ^ xors[f]) % bits;
            sig[f][b >> 6] |= (uint64_t)1 << (b & 63);
        }
    return sig;
}

static double sigSimilarity(const vector<vector<uint64_t>> &a, const vector<vector<uint64_t>> &b,
                            size_t denom) {
    if (denom == 0) return 0.0;
    double total = 0;
    for (size_t f = 0; f < a.size(); ++f) {
        size_t c = 0;
        for (size_t i = 0; i < a[f].size(); ++i) c += __builtin_popcountll(a[f][i] & b[f][i]);
        total += (double)c / (double)denom;
    }
    return total / (double)a.size();
}

// docs: documents separated by the ASCII record separator (0x1e); the FIRST one is the reference.
// Returns malloc'd JSON: {"shingles":[..],"jaccard":[..],"minhash":[..]} (reference vs each other doc).
// Free with free_result().
EXPORT char *compare_docs(const char *docs, int k, int nfun, int bits) {
    if (k < 1) k = 3;
    if (nfun < 1) nfun = 50;
    if (bits < 64) bits = 1 << 16;
    if (bits > (1 << 24)) bits = 1 << 24;   // cap memory: nfun * bits / 8 bytes per signature

    vector<string> parts;
    string cur;
    for (const char *p = docs; *p; ++p) {
        if (*p == '\x1e') { parts.push_back(cur); cur.clear(); } else cur += *p;
    }
    parts.push_back(cur);

    std::mt19937 rng(12345);                // fixed seed: reproducible results
    vector<uint32_t> xors(nfun);
    for (auto &x : xors) x = rng();

    std::ostringstream js;
    js << "{\"shingles\":[";
    vector<std::set<uint32_t>> sh;
    for (size_t i = 0; i < parts.size(); ++i) {
        sh.push_back(shingles(parts[i], k));
        js << (i ? "," : "") << sh.back().size();
    }
    js << "],\"jaccard\":[";
    for (size_t i = 1; i < sh.size(); ++i) js << (i > 1 ? "," : "") << jaccard(sh[0], sh[i]);
    js << "],\"minhash\":[";
    auto refSig = signature(sh[0], xors, (uint32_t)bits);
    for (size_t i = 1; i < sh.size(); ++i) {
        auto sig = signature(sh[i], xors, (uint32_t)bits);   // one doc at a time: low memory
        js << (i > 1 ? "," : "") << sigSimilarity(refSig, sig, std::max(sh[0].size(), sh[i].size()));
    }
    js << "]}";

    string s = js.str();
    char *out = (char *)malloc(s.size() + 1);
    memcpy(out, s.c_str(), s.size() + 1);
    return out;
}

EXPORT void free_result(char *p) { free(p); }

#ifndef __EMSCRIPTEN__
#include <fstream>
#include <iostream>
// Native CLI, same interface as the original: file names on stdin, first one is the reference.
int main() {
    string name, all;
    vector<string> names;
    while (std::cin >> name) {
        std::ifstream f(name);
        std::stringstream ss;
        ss << f.rdbuf();
        if (!names.empty()) all += '\x1e';
        all += ss.str();
        names.push_back(name);
    }
    if (names.size() < 2) { std::cerr << "need at least 2 files\n"; return 1; }
    char *res = compare_docs(all.c_str(), 3, 50, 1 << 20);
    std::cout << res << "\n";
    free_result(res);
}
#endif
