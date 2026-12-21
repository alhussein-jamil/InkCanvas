#!/usr/bin/env python3
"""Render the UI icon paths as an editable, labeled SVG reference."""
import html
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
icons = json.loads((ROOT / 'assets/icons.json').read_text(encoding='utf-8'))
columns = 4
rows = (len(icons) + columns - 1) // columns
height = 100 + rows * 118
parts = [
    f'<svg xmlns="http://www.w3.org/2000/svg" width="662" height="{height}" viewBox="0 0 662 {height}">',
    '<title>InkCanvas toolbar and menu icons</title>',
    '<rect width="100%" height="100%" rx="20" fill="#f6f5ee"/>',
    '<g font-family="Lato, sans-serif" fill="#132f31">',
    '<text x="32" y="52" font-weight="700" font-size="30">InkCanvas icons</text>',
    f'<text x="630" y="50" text-anchor="end" font-size="18">{len(icons)} paths · 24 × 24</text>',
]
for i, (name, path) in enumerate(icons.items()):
    x, y = 24 + i % columns * 156, 80 + i // columns * 118
    parts.extend([
        f'<g transform="translate({x} {y})">',
        '<rect width="146" height="108" rx="12" fill="white"/>',
        f'<path d="{html.escape(path, quote=True)}" transform="translate(49 13) scale(2)" '
        'fill="none" stroke="#141414" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>',
        f'<text x="73" y="89" text-anchor="middle" font-size="17">{html.escape(name)}</text>',
        '</g>',
    ])
parts.append('</g></svg>')
out = ROOT / 'docs/images/icon-reference.svg'
content = '\n'.join(parts) + '\n'
if sys.argv[1:] == ['--check']:
    if not out.exists() or out.read_text(encoding='utf-8') != content:
        sys.exit('Icon reference is out of date; run python3 scripts/icon_reference.py')
elif sys.argv[1:]:
    sys.exit('Usage: python3 scripts/icon_reference.py [--check]')
else:
    out.write_text(content, encoding='utf-8')
