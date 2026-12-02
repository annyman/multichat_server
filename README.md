# multichat_server

Epoll-based multiplayer chat server with username registration, in-memory identities, unique colors, and broadcast messages.

## Docker

Build the image:

```sh
docker build -t multichat_server:latest .
```

Run the server:

```sh
docker run -d --name multichat-server -p 8080:8080 multichat_server:latest
```

The server binds to `0.0.0.0` and listens on TCP port `8080`.

View logs:

```sh
docker logs -f multichat-server
```

Stop and remove the container:

```sh
docker stop multichat-server
docker rm multichat-server
```

## Pull from GHCR

```sh
docker pull ghcr.io/annyman/multichat_server:latest
docker run -d --name multichat-server -p 8080:8080 ghcr.io/annyman/multichat_server:latest
```

## Build without Docker

Requires `clang` and `just`.

```sh
just build
./bin/server
```
