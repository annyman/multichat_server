# multichat_server

Epoll-based multiplayer chat server with username registration, in-memory identities, unique colors, and broadcast messages.

## Build

```sh
just build
```

## Run

```sh
./bin/server
```

Listens on port `8080`, incrementing if the port is busy. Requires `clang` and `just`.
