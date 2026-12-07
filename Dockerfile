FROM docker.io/emscripten/emsdk:latest AS build
WORKDIR /src
COPY Makefile simm_calculation.cpp index.html ./
RUN make wasm

FROM docker.io/library/nginx:alpine
COPY --from=build /src/dist /usr/share/nginx/html
