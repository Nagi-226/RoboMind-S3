"""Rebuild LVGL Flash fonts, then audit the generated C character maps.

Requires Node and lv_font_conv 1.5.3 under build/font-tools/node_modules.
NotoSansCJKsc-Regular.otf and its OFL license are documented in main/fonts/README.md.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "build/font-tools/NotoSansCJKsc-Regular.otf"
CONVERTER = ROOT / "build/font-tools/node_modules/lv_font_conv/lv_font_conv.js"
SHA256 = "2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b"
BODY_RANGES = "0x20-0x7E,0x3000-0x301F,0x4E00-0x9FFF,0xFF01-0xFF5E"


def cmap(path):
    text = path.read_text(encoding="utf-8")
    arrays = {name: [int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+", body)]
              for name, body in re.findall(r"static const uint16_t (unicode_list_\d+)\[\] = \{(.*?)\};", text, re.S)}
    maps = text.split("static const lv_font_fmt_txt_cmap_t cmaps[]", 1)[1].split("};", 1)[0]
    points = set()
    for start, length, unicode_list in re.findall(
            r"\.range_start = (\d+), \.range_length = (\d+),.*?\.unicode_list = (\w+)", maps, re.S):
        start, length = int(start), int(length)
        points.update(range(start, start + length) if unicode_list == "NULL"
                      else (start + value for value in arrays[unicode_list]))
    return points


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true", help="Audit without regenerating")
    parser.add_argument("--body", action="store_true", help="Also rebuild the large 16px body font")
    args = parser.parse_args()
    symbols = "".join(sorted(set(re.findall(r"[\u3000-\u303f\u4e00-\u9fff\uff00-\uffef]",
                                           (ROOT / "main/device_ui.cpp").read_text(encoding="utf-8")))))
    if not args.check:
        if hashlib.sha256(SOURCE.read_bytes()).hexdigest() != SHA256:
            raise SystemExit("Unexpected source font SHA256")
        version = json.loads(CONVERTER.with_name("package.json").read_text())["version"]
        if version != "1.5.3":
            raise SystemExit("Expected lv_font_conv 1.5.3")
        targets = [("robomind_ui_12", 12, ["--range", "0x20-0x7E", "--symbols", symbols])]
        if args.body:
            targets.append(("robomind_cjk_16", 16, ["--range", BODY_RANGES]))
        for name, size, selection in targets:
            subprocess.run(["node", str(CONVERTER), "--font", str(SOURCE), *selection,
                            "--size", str(size), "--bpp", "2", "--format", "lvgl",
                            "--no-compress", "--no-kerning", "--lv-include", "lvgl.h",
                            "--lv-font-name", name, "-o", str(ROOT / f"main/fonts/{name}.c")], check=True)
            generated = ROOT / f"main/fonts/{name}.c"
            generated.write_bytes(generated.read_bytes().rstrip(b"\r\n") + b"\n")
    required = set(range(0x20, 0x7F)) | set(map(ord, symbols))
    report = {"source_sha256": SHA256, "converter": "lv_font_conv 1.5.3", "ui_cjk_characters": len(symbols)}
    for name in ("robomind_ui_12", "robomind_cjk_16"):
        points = cmap(ROOT / f"main/fonts/{name}.c")
        missing = sorted(required - points)
        report[name] = {"mapped_glyphs": len(points), "missing_ui": [f"U+{cp:04X}" for cp in missing]}
        if missing:
            raise SystemExit(json.dumps(report, ensure_ascii=False))
    output = ROOT / "build/terminal-validation/font-coverage.json"
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(report, ensure_ascii=False))


if __name__ == "__main__":
    main()
