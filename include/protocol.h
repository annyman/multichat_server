#pragma once

#include <arpa/inet.h>
#include <stdint.h>
#include <string.h>

enum PacketType : uint8_t { PKT_MSG = 1, PKT_SYS = 2 };

#pragma pack(push, 1)
struct ChatHeader {
  uint8_t type;
  uint32_t sender_id;
  uint16_t length;
};

#pragma pack(pop)

#define HDR_LEN 7
#define MAX_BODY 1024

static void encode_header(uint8_t w[HDR_LEN], const struct ChatHeader *h) {
  uint32_t id = htonl(h->sender_id);
  uint16_t len = htons(h->length);

  w[0] = h->type;
  memcpy(w + 1, &id, 4);
  memcpy(w + 5, &len, 2);
}

static void decode_header(const uint8_t w[HDR_LEN], struct ChatHeader *h) {
  uint32_t id;
  uint16_t len;

  memcpy(&id, w + 1, 4);
  memcpy(&len, w + 5, 2);
  h->type = w[0];
  h->sender_id = ntohl(id);
  h->length = ntohs(len);
}
