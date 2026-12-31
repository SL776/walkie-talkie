#include "walkie_proto.h"

#include <stddef.h>

enum {
    PS_WAIT_MAGIC = 0,
    PS_WAIT_VERSION,
    PS_WAIT_TYPE,
    PS_WAIT_LEN_LO,
    PS_WAIT_LEN_HI,
    PS_PAYLOAD,
};

uint16_t walkie_proto_encode(uint8_t type, const uint8_t *payload, uint16_t len,
                             uint8_t *out)
{
    if (out == NULL || len > WALKIE_PROTO_PAYLOAD_MAX) return 0;
    if (len > 0 && payload == NULL) return 0;

    out[0] = WALKIE_PROTO_MAGIC;
    out[1] = WALKIE_PROTO_VERSION;
    out[2] = type;
    out[3] = (uint8_t)(len & 0xffu);
    out[4] = (uint8_t)((len >> 8) & 0xffu);
    for (uint16_t i = 0; i < len; i++) out[5 + i] = payload[i];
    return (uint16_t)(5u + len);
}

void walkie_parser_init(walkie_parser_t *p)
{
    p->state = PS_WAIT_MAGIC;
    p->len = 0;
    p->type = 0;
    p->payload_len = 0;
}

bool walkie_parser_feed(walkie_parser_t *p, uint8_t byte, uint8_t *type,
                        uint8_t *payload, uint16_t *payload_len)
{
    switch (p->state) {
    case PS_WAIT_MAGIC:
        if (byte == WALKIE_PROTO_MAGIC) p->state = PS_WAIT_VERSION;
        return false;
    case PS_WAIT_VERSION:
        if (byte == WALKIE_PROTO_VERSION) {
            p->state = PS_WAIT_TYPE;
        } else {
            p->state = PS_WAIT_MAGIC;
        }
        return false;
    case PS_WAIT_TYPE:
        p->type = byte;
        p->state = PS_WAIT_LEN_LO;
        return false;
    case PS_WAIT_LEN_LO:
        p->payload_len = byte;
        p->state = PS_WAIT_LEN_HI;
        return false;
    case PS_WAIT_LEN_HI:
        p->payload_len |= (uint16_t)byte << 8;
        if (p->payload_len > WALKIE_PROTO_PAYLOAD_MAX) {
            p->state = PS_WAIT_MAGIC;
            return false;
        }
        p->len = 0;
        if (p->payload_len == 0) {
            p->state = PS_WAIT_MAGIC;
            *type = p->type;
            *payload_len = 0;
            return true;
        }
        p->state = PS_PAYLOAD;
        return false;
    case PS_PAYLOAD:
        p->buf[p->len++] = byte;
        if (p->len < p->payload_len) return false;
        p->state = PS_WAIT_MAGIC;
        *type = p->type;
        *payload_len = p->payload_len;
        for (uint16_t i = 0; i < p->payload_len; i++) payload[i] = p->buf[i];
        return true;
    default:
        p->state = PS_WAIT_MAGIC;
        return false;
    }
}
