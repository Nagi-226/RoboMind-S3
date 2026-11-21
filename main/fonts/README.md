# Terminal Flash fonts

Source: Noto Sans CJK SC Regular, licensed under SIL Open Font License 1.1.
The redistribution license is preserved in `OFL.txt`.

- Font: https://raw.githubusercontent.com/notofonts/noto-cjk/main/Sans/OTF/SimplifiedChinese/NotoSansCJKsc-Regular.otf
- License: https://raw.githubusercontent.com/notofonts/noto-cjk/main/Sans/LICENSE
- SHA256: `2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b`
- Converter: `lv_font_conv` 1.5.3
- LVGL 8, 2 bits per pixel, no compression or kerning, Flash constant bitmaps.

Place the source at `build/font-tools/NotoSansCJKsc-Regular.otf` and install
the converter there with `npm install --prefix build/font-tools lv_font_conv@1.5.3`.
Run `py tools/generate_terminal_fonts.py --body` to regenerate both fonts.
After changing fixed UI text, run `py tools/generate_terminal_fonts.py` to rebuild
the 12px subset and audit both generated character maps.
Use `--check` for a read-only coverage audit.

The 16px font contains ASCII, U+3000–301F punctuation, U+4E00–9FFF basic CJK
and U+FF01–FF5E fullwidth forms available in the source. The 12px font contains
ASCII and fixed UI CJK text. Dynamic sender names use the 16px font.
Emoji and extension CJK are displayed as `[?]`; original message bytes are retained.
