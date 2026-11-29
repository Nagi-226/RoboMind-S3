"""Prepare the optional local GPT dragon portraits and a 320x240 visual preview."""
import argparse
import hashlib
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


SHEET = 'GPT娘（白龙娘·成年）'
COMMIT = '220d256404e616158e9d1ef11fde759f08e31eec'
NAMES = {
    'index': '拼接布局与素材索引.json',
    'front': '原图切片/横版完整设定图_01_三视图_原图.png',
    'faces': '原图切片/横版完整设定图_02_表情_原图.png',
}
SHA256 = {
    'index': 'b9b329b99482b3af53e4f50baa07333aa8ca8b766175421892cb050c8bda61b5',
    'front': 'f798193c74f2ab613b9f1bb62aba52deb07152edd28add5b8dd29fb552462385',
    'faces': '6806523c2536ed9af08b3904a66a5839301f49f16b5be6d28f7499536ad40c59',
}
GROUPS = {'front': '01_三视图', 'faces': '02_表情'}
STATES = {
    'boot': ('front', 'A01_三视图_正面', '正在启动', 'GPT 白龙娘 / 正在启动'),
    'idle': ('faces', 'B01_表情_自然微笑', '就绪', '可以在 LanChat 里问我。'),
    'thinking': ('faces', 'B07_表情_认真', '思考中', '正在整理回答，请稍等。'),
    'speaking': ('faces', 'B03_表情_惊讶', '播报中', '我已经整理好板端的状态。\n需要我继续查看链路吗？'),
    'offline': ('faces', 'B02_表情_平静', '已离线', '连接已断开，等待 PC 重连。'),
}


def load_portraits(folder, *, sheet_name=SHEET, hashes=SHA256, states=STATES):
    paths = {key: folder / name for key, name in NAMES.items()}
    for key, path in paths.items():
        if hashlib.sha256(path.read_bytes()).hexdigest() != hashes[key]:
            raise ValueError(f'{sheet_name} source differs from {COMMIT}: {path}')
    index = json.loads(paths['index'].read_text(encoding='utf-8-sig'))
    if index['character'] != sheet_name:
        raise ValueError(f'Expected {sheet_name}')
    sections = {section['group']: section for section in index['sections']}
    labels = {asset['id']: asset['label'] for asset in index['assets']}
    portraits, metadata = {}, {}
    for state, (key, asset_id, status, _) in states.items():
        group = GROUPS[key]
        cells = [item for item in index['placements'] if item['group'] == group]
        item = next(item for item in cells if item['id'] == asset_id)
        # The published native slices keep 40 px to the left of the first cell and
        # start 30 px before the section's y. Placements refer to the full board.
        origin_x = min(item['cell'][0] for item in cells) - 40
        origin_y = sections[group]['y'] - 30
        x, y = item['x'] - origin_x, item['y'] - origin_y
        box = (x, y, x + item['width'], y + item['height'])
        with Image.open(paths[key]) as sheet:
            if item['scale'] != 1 or not (0 <= x < box[2] <= sheet.width and 0 <= y < box[3] <= sheet.height):
                raise ValueError(f'Invalid native crop for {asset_id}: {box}')
            picture = sheet.crop(box).convert('RGBA')
        picture.thumbnail((140, 138), Image.Resampling.LANCZOS)
        portraits[state] = picture
        metadata[state] = {'asset_id': asset_id, 'source_label': labels[asset_id],
                           'screen_status': status, 'slice': NAMES[key], 'crop_xyxy': box}
    return portraits, metadata


def write_header(portraits, output, *, prefix="dragon", title="Sheet 02", docs="gpt-dragon-display.md"):
    parts = [
        f'// Local {title} artwork at {COMMIT}; see docs/{docs}.\n#pragma once\n#include "lvgl.h"\n',
        '#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP != 1\n'
        '#error "Local portrait assets expect ST7789 RGB565 wire byte order"\n#endif\n',
    ]
    for name, picture in portraits.items():
        pixels = bytearray()
        for r, g, b, a in picture.getdata():
            rgb = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            pixels.extend((rgb >> 8, rgb & 255, a))
        symbol = f'{prefix}_{name}'
        parts.append(f'static const unsigned char {symbol}_pixels[] = {{\n')
        parts.extend(','.join(map(str, pixels[i:i + 60])) + ',\n' for i in range(0, len(pixels), 60))
        parts.append(
            f'}};\nstatic const lv_img_dsc_t {symbol} = {{ .header = {{ .cf = LV_IMG_CF_TRUE_COLOR_ALPHA, '
            f'.always_zero = 0, .reserved = 0, .w = {picture.width}, .h = {picture.height} }}, '
            f'.data_size = sizeof({symbol}_pixels), .data = {symbol}_pixels }};\n'
        )
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(''.join(parts), encoding='utf-8')


def preview(portraits, destination, font_path, *, states=STATES, claude=False):
    font = ImageFont.truetype(font_path, 16)
    strip = Image.new('RGB', (320 * 3 + 32, 240 * 2 + 24), '#c6c2d0')
    destination.mkdir(parents=True, exist_ok=True)
    start, end = ((155, 67, 31), (92, 36, 20)) if claude else ((253, 252, 255), (225, 225, 235))
    halo, rim, flecks = ('#e49a59', '#e8aa6a', ('#d88845', '#ffd39d')) if claude else ('#ffffff', '#c3b4df', ('#b2a0cc', '#d7cbe8'))
    panel, border, ink = ('#ffefd6', '#d69351', '#502114') if claude else ('#fffbff', '#b8aac9', '#302438')
    for i, (name, portrait) in enumerate(portraits.items()):
        _, _, status, caption = states[name]
        frame = Image.new('RGBA', (320, 240))
        draw = ImageDraw.Draw(frame)
        for y in range(240):
            rgb = tuple(round(a + (b - a) * y / 239) for a, b in zip(start, end))
            draw.line((0, y, 319, y), fill=rgb)
        draw.rounded_rectangle((76, 26, 243, 171), radius=12, fill=halo, outline=rim, width=2)
        for n, (x, y) in enumerate(((57, 61), (75, 119), (256, 75), (239, 136))):
            draw.polygon(((x + 5, y - 2), (x + 12, y + 5), (x + 5, y + 12), (x - 2, y + 5)),
                         fill=flecks[n % 2])
        frame.alpha_composite(portrait, ((320 - portrait.width) // 2, 30))
        draw.text((10, 5), 'Claude 大小姐' if claude else 'GPT 白龙娘', font=font, fill='#fff4df' if claude else '#30213f', anchor='lt')
        draw.text((313, 5), status, font=font, fill='#ffe2ab' if claude else '#493461', anchor='rt')
        draw.rounded_rectangle((8, 174, 311, 235), radius=8, fill=panel, outline=border, width=2)
        draw.multiline_text((15, 181), caption, spacing=3, font=font, fill=ink)
        frame.convert('RGB').save(destination / (name + '.png'))
        strip.paste(frame, (8 + i % 3 * 328, 8 + i // 3 * 248))
    strip.save(destination / 'states.png')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path, help='Sheet 02 directory containing the asset index and 原图切片')
    parser.add_argument('--output', type=Path, default=Path('build/private-dragon-assets/dragon_assets.h'))
    parser.add_argument('--preview', type=Path)
    parser.add_argument('--font', default='C:/Windows/Fonts/msyh.ttc', help='Chinese font for the optional preview')
    args = parser.parse_args()
    portraits, metadata = load_portraits(args.source)
    write_header(portraits, args.output)
    if args.preview:
        preview(portraits, args.preview, args.font)
        (args.preview / 'source-manifest.json').write_text(json.dumps(
            {'character': SHEET, 'commit': COMMIT, 'sha256': SHA256, 'states': metadata},
            ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print('Compiled GPT portraits: ' + ', '.join(f'{name}={im.width}x{im.height}' for name, im in portraits.items()))


if __name__ == '__main__':
    main()
