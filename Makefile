SRC := detector.cpp

.PHONY: wasm clean
wasm:
	mkdir -p dist
	em++ $(SRC) -O2 -std=c++17 -s MODULARIZE=1 -s EXPORT_NAME=createDetector \
	  -s EXPORTED_FUNCTIONS=_compare_docs,_free_result \
	  -s EXPORTED_RUNTIME_METHODS=ccall,UTF8ToString -s ALLOW_MEMORY_GROWTH=1 \
	  -o dist/detector.js
	cp index.html credits.html dist/

clean:
	rm -rf dist
