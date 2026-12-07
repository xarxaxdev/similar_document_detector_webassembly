FROM docker.io/emscripten/emsdk:latest AS build
WORKDIR /src
COPY simm_calculation.cpp index.html ./
RUN mkdir dist && em++ simm_calculation.cpp -O2 -std=c++17 \
      -s MODULARIZE=1 -s EXPORT_NAME=createDetector \
      -s EXPORTED_FUNCTIONS=_compare_docs,_free_result \
      -s EXPORTED_RUNTIME_METHODS=ccall,UTF8ToString \
      -s ALLOW_MEMORY_GROWTH=1 -o dist/detector.js \
 && cp index.html dist/

FROM docker.io/library/nginx:alpine
COPY --from=build /src/dist /usr/share/nginx/html
