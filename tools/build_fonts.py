#!/usr/bin/env python3
"""Regenerate bundled Chinese subset fonts from Noto Sans CJK SC (SIL OFL 1.1).

Usage:
    python3 tools/build_fonts.py /path/to/NotoSansCJKsc-Regular.otf

Uses lv_font_conv (run via npx if not installed locally). Only ASCII 0x20-0x7E
and the Chinese characters below are embedded, so flash cost stays small.
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "assets" / "fonts"

BODY_STRINGS = [
    "半双工语音链路",
    "主机（开热点）",
    "客人（连主机）",
    "上下键选择  确定键确认",
    "CODE:102 // 待机",
    "长按确定键返回菜单",
    "PTT CH-06 // 对讲中",
    "按住确定键说话  双击挂断",
    "等待对方连接...",
    "Wi-Fi 启动失败",
    "连接已断开",
    "正在收听",
    "正在讲话",
]

TITLE_STRINGS = [
    "对讲机",
]


def unique_non_ascii(strings: list[str]) -> str:
    seen: list[str] = []
    for s in strings:
        for ch in s:
            if ord(ch) >= 0x80 and ch not in seen:
                seen.append(ch)
    return "".join(sorted(seen))


def run_conv(otf: str, name: str, size: int, symbols: str) -> Path:
    out = OUT_DIR / f"{name}.c"
    conv = shutil.which("lv_font_conv")
    cmd = [conv] if conv else ["npx", "--yes", "lv_font_conv"]
    cmd += [
        "--font", otf,
        "--range", "0x20-0x7E",
        "--symbols", symbols,
        "--size", str(size),
        "--bpp", "4",
        "--format", "lvgl",
        "--no-compress",
        "--no-prefilter",
        "--no-kerning",
        "--lv-include", "lvgl.h",
        "--lv-font-name", name,
        "--output", str(out),
    ]
    subprocess.run(cmd, check=True, cwd="/tmp")
    return out


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit("usage: python3 tools/build_fonts.py /path/to/NotoSansCJKsc-Regular.otf")
    otf = sys.argv[1]
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    run_conv(otf, "app_font_16", 16, unique_non_ascii(BODY_STRINGS))
    run_conv(otf, "app_font_24", 24, unique_non_ascii(TITLE_STRINGS))
    print("fonts generated in", OUT_DIR)


if __name__ == "__main__":
    main()
