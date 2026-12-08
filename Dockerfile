FROM docker.io/emscripten/emsdk:latest AS build
WORKDIR /src
COPY Makefile detector.cpp index.html credits.html ./

RUN make wasm

FROM docker.io/library/nginx:alpine
COPY --from=build /src/dist /usr/share/nginx/html
