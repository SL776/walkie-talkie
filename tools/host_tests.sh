#!/bin/sh
# 纯逻辑层宿主测试:不依赖 ESP-IDF,在普通电脑上用系统 C 编译器跑。
set -e
cd "$(dirname "$0")/.."

CC="${CC:-cc}"
CFLAGS="-std=c11 -Wall -Wextra -Werror -Imain"

echo "== walkie proto =="
$CC $CFLAGS tests/test_walkie_proto.c main/walkie_proto.c -o /tmp/walkie_test_proto
/tmp/walkie_test_proto

echo "== glyph coverage =="
python3 tools/check_glyphs.py

echo "all host tests passed"
