#include <stdlib.h>

#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/socket.h>

// user defined
#include "protocol.h"

#define MAX_CLIENTS 64
#define MAX_USERS 64
#define NAME_LEN 32
#define BUF_CAP 8192

struct User {
  char name[NAME_LEN];
  uint32_t id;
  int color;
  int online;
};

struct Client {
  int fd;
  uint32_t id;
  struct User *user;
  int ready;
  size_t in_len;
  uint8_t in[BUF_CAP];
  size_t out_len, out_sent;
  uint8_t out[BUF_CAP];
};

static int ep;
static struct Client *clients[MAX_CLIENTS];
static int nclients;
static struct User users[MAX_USERS];
static int nusers;

static void set_nonblock(int fd) {
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
}

static int queue_out(struct Client *c, const void *buf, size_t n) {
  if (c->out_len + n > sizeof(c->out))
    return -1;

  memcpy(c->out + c->out_len, buf, n);
  c->out_len += n;

  struct epoll_event ev = {.events = EPOLLIN | EPOLLOUT, .data.ptr = c};
  epoll_ctl(ep, EPOLL_CTL_MOD, c->fd, &ev);
  return 0;
}

static int send_sys(struct Client *c, const char *body, size_t len) {
  uint8_t pkt[HDR_LEN + MAX_BODY];
  struct ChatHeader h = {
      .type = PKT_SYS, .sender_id = 0, .length = (uint16_t)len};

  encode_header(pkt, &h);
  memcpy(pkt + HDR_LEN, body, len);
  return queue_out(c, pkt, HDR_LEN + len);
}

static void close_client(struct Client *c) {
  if (c->user) {
    c->user->online = 0;
    printf("\033[1;31m[*] %s disconnected (id %u)\033[0m\n", c->user->name,
           c->user->id);

    char msg[64];
    int n = snprintf(msg, sizeof(msg), "leave %u", c->user->id);
    for (int i = 0; i < nclients; i++)
      if (clients[i] != c && clients[i]->ready)
        send_sys(clients[i], msg, n);
  }

  epoll_ctl(ep, EPOLL_CTL_DEL, c->fd, NULL);
  close(c->fd);

  for (int i = 0; i < nclients; i++) {
    if (clients[i] == c) {
      clients[i] = clients[--nclients];
      break;
    }
  }
  free(c);
}

static void broadcast(const uint8_t *pkt, size_t n) {
  for (int i = 0; i < nclients; i++)
    if (clients[i]->ready)
      queue_out(clients[i], pkt, n);
}

static struct User *find_user_by_name(const char *name) {
  for (int i = 0; i < nusers; i++)
    if (strcmp(users[i].name, name) == 0)
      return &users[i];
  return NULL;
}

static struct User *find_user_by_id(uint32_t id) {
  for (int i = 0; i < nusers; i++)
    if (users[i].id == id)
      return &users[i];
  return NULL;
}

static int color_used(int color) {
  for (int i = 0; i < nusers; i++)
    if (users[i].color == color)
      return 1;
  return 0;
}

static uint32_t make_id(const char *name) {
  uint32_t h = 2166136261u;

  while (*name) {
    h ^= (uint8_t)*name++;
    h *= 16777619u;
  }

  if (!h)
    h = 1;
  while (find_user_by_id(h))
    h++;
  return h;
}

static int pick_color(uint32_t id) {
  int color = 16 + (int)(id % 216);

  while (color_used(color))
    color = 16 + ((color - 16 + 1) % 216);
  return color;
}

static int register_client(struct Client *c, const uint8_t *body,
                           uint16_t len) {
  static const char prefix[] = "request_id ";
  size_t plen = sizeof(prefix) - 1;

  if (len <= plen || memcmp(body, prefix, plen) != 0)
    return -1;

  size_t n = len - plen;
  if (n >= NAME_LEN)
    return -1;

  char name[NAME_LEN];
  memcpy(name, body + plen, n);
  name[n] = '\0';

  for (size_t i = 0; i < n; i++)
    if (name[i] == ' ' || name[i] == '\t')
      return -1;

  struct User *u = find_user_by_name(name);
  if (u && u->online)
    return -1;

  if (!u) {
    if (nusers >= MAX_USERS)
      return -1;

    u = &users[nusers];
    snprintf(u->name, sizeof(u->name), "%s", name);
    u->id = make_id(u->name);
    u->color = pick_color(u->id);
    nusers++;
  }

  u->online = 1;
  c->user = u;
  c->id = u->id;
  c->ready = 1;

  printf("\033[1;32m[*] %s joined (id %u, color %d)\033[0m\n", u->name, u->id,
         u->color);

  char msg[MAX_BODY];
  int m = snprintf(msg, sizeof(msg), "ok %u %d", u->id, u->color);
  if (send_sys(c, msg, m))
    return -1;

  for (int i = 0; i < nusers; i++) {
    if (!users[i].online || &users[i] == u)
      continue;

    m = snprintf(msg, sizeof(msg), "join %u %d %s", users[i].id,
                 users[i].color, users[i].name);
    if (send_sys(c, msg, m))
      return -1;
  }

  m = snprintf(msg, sizeof(msg), "join %u %d %s", u->id, u->color, u->name);
  for (int i = 0; i < nclients; i++)
    if (clients[i] != c && clients[i]->ready)
      send_sys(clients[i], msg, m);

  return 0;
}

static int parse(struct Client *c) {
  while (c->in_len >= HDR_LEN) {
    struct ChatHeader h;
    decode_header(c->in, &h);

    if (h.length > MAX_BODY)
      return -1;

    size_t total = HDR_LEN + h.length;
    if (c->in_len < total)
      break;

    uint8_t *body = c->in + HDR_LEN;

    if (!c->ready) {
      if (register_client(c, body, h.length))
        return -1;
    } else {
      if (h.sender_id != c->id)
        return -1;

      if (h.length == 5 && memcmp(body, "close", 5) == 0)
        return -1;

      uint8_t pkt[HDR_LEN + MAX_BODY];
      struct ChatHeader out = {
          .type = PKT_MSG, .sender_id = c->id, .length = h.length};
      encode_header(pkt, &out);
      memcpy(pkt + HDR_LEN, body, h.length);
      broadcast(pkt, total);
    }

    c->in_len -= total;
    memmove(c->in, c->in + total, c->in_len);
  }
  return 0;
}

static int read_client(struct Client *c) {
  for (;;) {
    ssize_t n = read(c->fd, c->in + c->in_len, sizeof(c->in) - c->in_len);

    if (n > 0) {
      c->in_len += n;
      if (parse(c))
        return -1;
      if (c->in_len == sizeof(c->in))
        return -1;
    } else if (n == 0) {
      return -1;
    } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
      return 0;
    } else {
      return -1;
    }
  }
}

static int write_client(struct Client *c) {
  while (c->out_sent < c->out_len) {
    ssize_t n = write(c->fd, c->out + c->out_sent, c->out_len - c->out_sent);

    if (n > 0) {
      c->out_sent += n;
    } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return 0;
    } else {
      return -1;
    }
  }

  c->out_len = c->out_sent = 0;
  struct epoll_event ev = {.events = EPOLLIN, .data.ptr = c};
  epoll_ctl(ep, EPOLL_CTL_MOD, c->fd, &ev);
  return 0;
}

static void accept_clients(int srv) {
  for (;;) {
    struct sockaddr_in c_addr;
    socklen_t c_len = sizeof(c_addr);
    int fd = accept(srv, (struct sockaddr *)&c_addr, &c_len);

    if (fd < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        return;
      err(EXIT_FAILURE, "\n[!] accept");
    }

    if (nclients == MAX_CLIENTS) {
      close(fd);
      continue;
    }

    set_nonblock(fd);

    struct Client *c = calloc(1, sizeof(*c));
    if (!c) {
      close(fd);
      continue;
    }

    c->fd = fd;
    clients[nclients++] = c;

    struct epoll_event ev = {.events = EPOLLIN, .data.ptr = c};
    epoll_ctl(ep, EPOLL_CTL_ADD, fd, &ev);

    printf("[*] Client found! IP: %s:%d\n", inet_ntoa(c_addr.sin_addr),
           ntohs(c_addr.sin_port));
  }
}

int main() {
  signal(SIGPIPE, SIG_IGN);

  int srv = socket(AF_INET, SOCK_STREAM, 0);
  int port = 8080;
  int one = 1;

  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

  struct sockaddr_in addr = {0};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;

  for (;;) {
    addr.sin_port = htons(port);
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) == 0)
      break;

    printf("[!] Port %d unavailable, trying %d\n", port, port + 1);
    if (++port > 65535)
      err(EXIT_FAILURE, "\n[!] bind");
  }

  printf("[*] Listening on port %d\n", port);

  set_nonblock(srv);
  if (listen(srv, 128) == -1)
    err(EXIT_FAILURE, "\n[!] listen");

  ep = epoll_create1(0);
  struct epoll_event ev = {.events = EPOLLIN, .data.ptr = NULL};
  epoll_ctl(ep, EPOLL_CTL_ADD, srv, &ev);

  struct epoll_event evs[MAX_CLIENTS + 1];

  while (1) {
    int n = epoll_wait(ep, evs, MAX_CLIENTS + 1, -1);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      err(EXIT_FAILURE, "\n[!] epoll_wait");
    }

    for (int i = 0; i < n; i++) {
      struct Client *c = evs[i].data.ptr;

      if (!c) {
        accept_clients(srv);
        continue;
      }

      if (evs[i].events & (EPOLLERR | EPOLLHUP)) {
        close_client(c);
        continue;
      }
      if ((evs[i].events & EPOLLIN) && read_client(c)) {
        close_client(c);
        continue;
      }
      if ((evs[i].events & EPOLLOUT) && write_client(c))
        close_client(c);
    }
  }
}
