// Host-only tests for the protocol framing. No ESP-IDF needed.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/walkie_proto.h"

static void test_hello_roundtrip(void)
{
    uint8_t frame[WALKIE_PROTO_FRAME_MAX];
    uint8_t role = WALKIE_ROLE_GUEST;
    uint16_t flen = walkie_proto_encode(WALKIE_MSG_HELLO, &role, 1, frame);
    assert(flen == 6);

    walkie_parser_t p;
    walkie_parser_init(&p);
    uint8_t type, payload[WALKIE_PROTO_PAYLOAD_MAX];
    uint16_t plen = 0;
    bool got = false;
    for (uint16_t i = 0; i < flen; i++) {
        got = walkie_parser_feed(&p, frame[i], &type, payload, &plen);
    }
    assert(got);
    assert(type == WALKIE_MSG_HELLO && plen == 1 && payload[0] == role);
    printf("ok hello roundtrip\n");
}

static void test_audio_roundtrip(void)
{
    uint8_t frame[WALKIE_PROTO_FRAME_MAX];
    uint8_t audio[WALKIE_AUDIO_BYTES];
    for (uint16_t i = 0; i < WALKIE_AUDIO_BYTES; i++) audio[i] = (uint8_t)(i & 0xff);
    uint16_t flen = walkie_proto_encode(WALKIE_MSG_AUDIO, audio,
                                        WALKIE_AUDIO_BYTES, frame);
    assert(flen == WALKIE_PROTO_FRAME_MAX);

    walkie_parser_t p;
    walkie_parser_init(&p);
    uint8_t type, payload[WALKIE_PROTO_PAYLOAD_MAX];
    uint16_t plen = 0;
    bool got = false;
    for (uint16_t i = 0; i < flen; i++) {
        got = walkie_parser_feed(&p, frame[i], &type, payload, &plen);
    }
    assert(got);
    assert(type == WALKIE_MSG_AUDIO && plen == WALKIE_AUDIO_BYTES);
    assert(memcmp(payload, audio, WALKIE_AUDIO_BYTES) == 0);
    printf("ok audio roundtrip\n");
}

static void test_split_stream_resync(void)
{
    uint8_t frame[WALKIE_PROTO_FRAME_MAX];
    uint8_t role = WALKIE_ROLE_HOST;
    uint16_t flen = walkie_proto_encode(WALKIE_MSG_HELLO, &role, 1, frame);

    walkie_parser_t p;
    walkie_parser_init(&p);
    uint8_t type, payload[WALKIE_PROTO_PAYLOAD_MAX];
    uint16_t plen = 0;
    bool got = false;

    // 先喂垃圾和错误版本号,解析器应自行重新对齐。
    for (int i = 0; i < 8; i++) {
        walkie_parser_feed(&p, 0x00, &type, payload, &plen);
    }
    walkie_parser_feed(&p, WALKIE_PROTO_MAGIC, &type, payload, &plen);
    walkie_parser_feed(&p, 0x09, &type, payload, &plen); // 错误版本

    for (uint16_t i = 0; i < flen; i++) {
        got = walkie_parser_feed(&p, frame[i], &type, payload, &plen);
    }
    assert(got);
    assert(type == WALKIE_MSG_HELLO && plen == 1 && payload[0] == role);
    printf("ok split stream resync\n");
}

static void test_oversize_length_dropped(void)
{
    walkie_parser_t p;
    walkie_parser_init(&p);
    uint8_t type, payload[WALKIE_PROTO_PAYLOAD_MAX];
    uint16_t plen = 0;
    bool got = false;
    // 长度声明 0x0300 = 768,超过负载上限,整帧丢弃。
    uint8_t bad[5] = { WALKIE_PROTO_MAGIC, WALKIE_PROTO_VERSION,
                       WALKIE_MSG_AUDIO, 0x00, 0x03 };
    for (uint8_t i = 0; i < 5; i++) {
        got = walkie_parser_feed(&p, bad[i], &type, payload, &plen);
    }
    assert(!got);
    printf("ok oversize dropped\n");
}

int main(void)
{
    test_hello_roundtrip();
    test_audio_roundtrip();
    test_split_stream_resync();
    test_oversize_length_dropped();
    printf("all proto tests passed\n");
    return 0;
}
