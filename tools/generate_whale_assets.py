"""Convert user-selected local reference crops to bounded LVGL RGB565+alpha assets.

Source pictures remain local until their distribution permission is confirmed.
The generated header belongs under ignored build/private-whale-assets/.
"""
import argparse
from pathlib import Path
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument('--source', required=True)
parser.add_argument('--output', default='build/private-whale-assets/whale_assets.h')
parser.add_argument('--color16-swap', type=int, choices=(0, 1), default=1,
                    help='Match CONFIG_LV_COLOR_16_SWAP; this ST7789 firmware uses 1.')
args = parser.parse_args()
source, target = Path(args.source), Path(args.output)
target.parent.mkdir(parents=True, exist_ok=True)
parts = ['// Local user-provided reference artwork. Do not distribute without permission.\n#pragma once\n#include "lvgl.h"\n']
parts.append('#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP != '+str(args.color16_swap)+'\n#error "Regenerate whale assets for the configured LVGL RGB565 byte order"\n#endif\n')
for name, filename, bounds in [('idle','smile.png',(176,146)),('thinking','serious.png',(176,146)),
                               ('speaking','happy.png',(176,146)),('offline','quiet.png',(176,146)),
                               ('boot','portrait.png',(164,184))]:
    picture=Image.open(source/filename).convert('RGBA')
    picture.thumbnail(bounds,Image.Resampling.LANCZOS)
    pixels=bytearray()
    for r,g,b,a in picture.getdata():
        rgb=((r>>3)<<11)|((g>>2)<<5)|(b>>3)
        # LVGL's image decoder copies these into lv_color_t without a byte conversion.
        # Its 16_SWAP=1 representation is already in the ST7789 SPI byte order.
        pixels.extend((rgb>>8,rgb&255,a) if args.color16_swap else (rgb&255,rgb>>8,a))
    parts.append('static const unsigned char whale_'+name+'_pixels[] = {\n')
    parts.extend(','.join(str(x) for x in pixels[i:i+60])+',\n' for i in range(0,len(pixels),60))
    parts.append('};\nstatic const lv_img_dsc_t whale_'+name+' = { .header = { .cf = LV_IMG_CF_TRUE_COLOR_ALPHA, .always_zero = 0, .reserved = 0, .w = '+str(picture.width)+', .h = '+str(picture.height)+' }, .data_size = '+str(len(pixels))+', .data = whale_'+name+'_pixels };\n')
target.write_text(''.join(parts),encoding='utf-8')
print('Generated five bounded local images:',target)
