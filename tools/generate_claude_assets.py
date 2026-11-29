"""Prepare the optional local Claude portraits from the fixed Sheet 11 source."""
import argparse
import json
from pathlib import Path

from generate_dragon_assets import COMMIT, load_portraits, preview, write_header

SHEET = 'Claude娘（Anthropic / 橘发与菊花纹）'
SHA256 = {
    'index': '9ae4849b5d96b75f11536755f3e279e5444a137733381761af59c6f5f3f53431',
    'front': '84b6bbdd530de57cfabe4b0b696031edba71dc55a5581834aa12b55edcc375f8',
    'faces': '65e5c5a4be08a8a6d3d3081a57b3b8df83a16c7bb43766abd3fa08d60a374cd7',
}
STATES = {
    'boot': ('front', 'A01_三视图_正面', '正在启动', 'Claude 娘 / 正在启动'),
    'idle': ('faces', 'B01_表情_自然微笑', '就绪', '您慢慢说，我在听。'),
    'thinking': ('faces', 'B07_表情_认真', '思考中', '请稍候，容我仔细想一想。'),
    'speaking': ('faces', 'B06_表情_闭眼轻笑', '播报中', '请放心，我为您说明目前的情况。'),
    'offline': ('faces', 'B02_表情_平静', '已离线', '连接已断开，等待 PC 重连。'),
}

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--output', type=Path, default=Path('build/private-claude-assets/claude_assets.h'))
    parser.add_argument('--preview', type=Path)
    parser.add_argument('--font', default='C:/Windows/Fonts/msyh.ttc')
    args = parser.parse_args()
    portraits, metadata = load_portraits(args.source, sheet_name=SHEET, hashes=SHA256, states=STATES)
    write_header(portraits, args.output, prefix='claude', title='Sheet 11', docs='claude-display.md')
    if args.preview:
        preview(portraits, args.preview, args.font, states=STATES, claude=True)
        (args.preview / 'source-manifest.json').write_text(json.dumps(
            {'character': SHEET, 'commit': COMMIT, 'sha256': SHA256, 'states': metadata},
            ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print('Prepared Claude portraits:', ', '.join(f'{name}={im.width}x{im.height}' for name, im in portraits.items()))
