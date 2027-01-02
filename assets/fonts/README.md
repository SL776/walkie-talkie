# 中文字库素材说明

本目录字体由 Noto Sans CJK SC（思源黑体，Google / Adobe）生成。

- 源文件：`NotoSansCJKsc-Regular.otf`（源文件不入库，本地生成时下载）
- 来源：https://github.com/notofonts/noto-cjk/tree/main/Sans/OTF/SimplifiedChinese
- 许可证：SIL Open Font License 1.1，全文见本目录 `OFL.txt`

## 生成文件与参数

| 文件 | 字号 | bpp | 压缩 | 用途 |
| --- | --- | --- | --- | --- |
| `app_font_16.c` | 16px（行高 20px） | 4 | 否 | 正文、菜单选项、状态、提示，含 ASCII 与界面所需中文 |
| `app_font_24.c` | 24px（行高 29px） | 4 | 否 | 标题“对讲机”，含 ASCII |

## 重新生成命令

```bash
python3 tools/build_fonts.py /path/to/NotoSansCJKsc-Regular.otf
```

字符清单维护在 `tools/build_fonts.py` 的 `BODY_STRINGS` 与 `TITLE_STRINGS` 中；
新增界面中文后，先改这两处清单重新生成字库，再运行 `./tools/host_tests.sh`
（会运行 `tools/check_glyphs.py` 检查是否有缺字）。
