#!/usr/bin/env python3
"""Render the UI icon paths as an editable, labeled SVG reference."""
import html
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
icons = json.loads((ROOT / 'assets/icons.json').read_text(encoding='utf-8'))
columns = 6
rows = (len(icons) + columns - 1) // columns
parts = [f'<svg xmlns="http://www.w3.org/2000/svg" width="720" height="{rows * 120}" viewBox="0 0 720 {rows * 120}">',
         '<rect width="100%" height="100%" fill="white"/>']
for i, (name, path) in enumerate(icons.items()):
    x, y = (i % columns) * 120, (i // columns) * 120
    parts.append(f'<g transform="translate({x} {y})"><path d="{html.escape(path, quote=True)}" transform="translate(36 16) scale(2)" fill="none" stroke="black" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/><text x="60" y="91" text-anchor="middle" font-family="sans-serif" font-size="14">{html.escape(name)}</text></g>')
parts.append('</svg>')
out = ROOT / 'docs/images/icon-reference.svg'
content = '\n'.join(parts) + '\n'
if sys.argv[1:] == ['--check']:
    if not out.exists() or out.read_text(encoding='utf-8') != content:
        sys.exit('Icon reference is out of date; run python3 scripts/icon_reference.py')
elif sys.argv[1:]:
    sys.exit('Usage: python3 scripts/icon_reference.py [--check]')
else:
    out.write_text(content, encoding='utf-8')
