"""Prepare the owner's private square avatar as a static circular LCD portrait."""
import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageOps

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('avatar', type=Path, help='Existing square local avatar')
parser.add_argument('--output', type=Path, default=Path('build/private-nagi-assets/nagi_assets.h'))
args = parser.parse_args()
size = 128
with Image.open(args.avatar) as image:
    image = ImageOps.exif_transpose(image)
    if image.width != image.height:
        parser.error('The avatar must be square')
    portrait = image.convert('RGB').resize((size, size), Image.Resampling.LANCZOS)
mask = Image.new('L', (size * 4, size * 4))
ImageDraw.Draw(mask).ellipse((1, 1, size * 4 - 2, size * 4 - 2), fill=255)
portrait.putalpha(mask.resize(portrait.size, Image.Resampling.LANCZOS))
pixels = bytearray()
for r, g, b, a in portrait.getdata():
    rgb = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
    pixels.extend((rgb >> 8, rgb & 255, a))
header = [
    '// Private user portrait. Do not distribute the generated header or firmware.\n',
    '#pragma once\n#include "lvgl.h"\n',
    '#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP != 1\n#error "Expected ST7789 RGB565 order"\n#endif\n',
    'static const unsigned char nagi_pixels[] = {\n',
]
header.extend(','.join(map(str, pixels[i:i+60])) + ',\n' for i in range(0, len(pixels), 60))
header.append(f'}};\nstatic const lv_img_dsc_t nagi_portrait = {{ .header = {{ .cf = LV_IMG_CF_TRUE_COLOR_ALPHA,'
              f' .always_zero = 0, .reserved = 0, .w = {size}, .h = {size} }}, .data_size = sizeof(nagi_pixels), .data = nagi_pixels }};\n')
args.output.parent.mkdir(parents=True, exist_ok=True)
args.output.write_text(''.join(header), encoding='utf-8')
