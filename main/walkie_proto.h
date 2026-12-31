// main/walkie_proto.h —— 联机报文编解码(纯 C,可宿主测试)。
//
// 链路是 TCP 可靠流,本身保证有序和重传,应用层只做定长帧拆分和版本校验。
// 帧格式(小端无关):
//   [0] 0x50 魔数   [1] 协议版本   [2] 类型
//   [3] 负载长度低字节  [4] 负载长度高字节  [5..] 负载
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define WALKIE_PROTO_MAGIC       0x50u
#define WALKIE_PROTO_VERSION     1u
#define WALKIE_AUDIO_SAMPLES     256u          // 每帧采样数
#define WALKIE_AUDIO_BYTES       (WALKIE_AUDIO_SAMPLES * 2u) // 16bit 单声道
#define WALKIE_PROTO_PAYLOAD_MAX WALKIE_AUDIO_BYTES
#define WALKIE_PROTO_FRAME_MAX   (5u + WALKIE_PROTO_PAYLOAD_MAX)

typedef enum {
    WALKIE_ROLE_HOST = 0,
    WALKIE_ROLE_GUEST,
} walkie_role_t;

typedef enum {
    WALKIE_MSG_HELLO = 1,  // 负载 [role]
    WALKIE_MSG_AUDIO = 2,  // 负载 256 个 16bit 单声道采样
    WALKIE_MSG_LEAVE = 3,  // 无负载
} walkie_msg_type_t;

// 编码一帧。out 至少 WALKIE_PROTO_FRAME_MAX 字节;返回帧长,0 表示参数非法。
uint16_t walkie_proto_encode(uint8_t type, const uint8_t *payload, uint16_t len,
                             uint8_t *out);

// 逐字节喂入的帧解析器。吐出完整一帧时返回 true。
typedef struct {
    uint8_t buf[WALKIE_PROTO_FRAME_MAX];
    uint16_t len;
    uint8_t state;
    uint8_t type;
    uint16_t payload_len;
} walkie_parser_t;

void walkie_parser_init(walkie_parser_t *p);
bool walkie_parser_feed(walkie_parser_t *p, uint8_t byte, uint8_t *type,
                         uint8_t *payload, uint16_t *payload_len);
