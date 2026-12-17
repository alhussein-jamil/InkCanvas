#!/usr/bin/env python3
from pathlib import Path

from markdown_it import MarkdownIt


root = Path(__file__).resolve().parents[1]
readme = (root / "README.md").read_text(encoding="utf-8")
html = MarkdownIt("commonmark").enable("table").render(readme)
html = html.replace('src="docs/', 'src="../docs/')
html = html.replace('href="docs/', 'href="../docs/')

page = f"""<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>InkCanvas README preview</title>
  <style>
    :root {{ color-scheme: light; }}
    * {{ box-sizing: border-box; }}
    body {{
      margin: 0;
      background: #f4f4f1;
      color: #171717;
      font: 16px/1.55 -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
      overflow-x: hidden;
    }}
    main {{
      max-width: 980px;
      margin: 24px auto;
      padding: 32px 44px 48px;
      background: white;
      border: 1px solid #dadad5;
      border-radius: 10px;
      box-shadow: 0 12px 40px rgba(0,0,0,.06);
    }}
    img {{ max-width: 100%; height: auto; }}
    h1, h2, h3 {{ line-height: 1.25; }}
    h1 {{ font-size: 2.25rem; margin-bottom: .35rem; }}
    h2 {{ margin-top: 2rem; border-bottom: 1px solid #e5e5df; padding-bottom: .35rem; }}
    pre {{ overflow-x: auto; padding: 14px; background: #f6f6f3; border-radius: 6px; }}
    code {{ font-family: ui-monospace, SFMono-Regular, Menlo, monospace; }}
    table {{ width: 100%; border-collapse: collapse; margin: 1rem 0; }}
    th, td {{ border: 1px solid #ddd; padding: 8px 10px; text-align: left; }}
    th {{ background: #f6f6f3; }}
    [align="center"] {{ text-align: center; }}
    a {{ color: #1f5fbf; }}
    @media (max-width: 700px) {{
      body {{ background: white; }}
      main {{ margin: 0; padding: 20px 18px 36px; border: 0; border-radius: 0; overflow-x: hidden; }}
      h1 {{ font-size: 1.75rem; }}
      pre {{ max-width: 100%; }}
      table {{ display: block; overflow-x: auto; white-space: nowrap; }}
    }}
  </style>
</head>
<body>
<main>
{html}
</main>
</body>
</html>
"""

(root / "build").mkdir(exist_ok=True)
(root / "build" / "readme-preview.html").write_text(page, encoding="utf-8")
print("Wrote build/readme-preview.html")
