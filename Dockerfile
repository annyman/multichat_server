# syntax=docker/dockerfile:1

FROM debian:bookworm-slim AS builder

RUN apt-get update \
    && apt-get install -y --no-install-recommends clang libc6-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /build
COPY include/protocol.h include/protocol.h
COPY src/main.c src/main.c
RUN clang -Wall -Wextra -O2 -static -Iinclude src/main.c -o /build/server

FROM scratch

LABEL org.opencontainers.image.source="https://github.com/annyman/multichat_server"

COPY --from=builder /build/server /server

EXPOSE 8080
ENTRYPOINT ["/server"]
