"""
Builds visualizer/index.html: one file that opens in any browser, offline.

    pip install ziglang     (a C++ compiler that can target the browser)
    python visualizer/build.py
"""

import base64
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent


def base64_of(path):
    return base64.b64encode(Path(path).read_bytes()).decode()


def compile_engine():
    zig = [os.environ["ZIG"]] if os.environ.get("ZIG") else [sys.executable, "-m", "ziglang"]
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder) / "lr.wasm"
        subprocess.run(
            [*zig, "c++", "-target", "wasm32-wasi", "-mexec-model=reactor", "-std=c++17", "-Oz", "-s",
             "-fno-exceptions", "-Wl,-z,stack-size=1048576", "-o", str(out),
             str(HERE / "src" / "wasm.cpp"), str(ROOT / "lr.cpp")],
            check=True)
        return base64_of(out)


def languages():
    found = []
    for path in sorted((ROOT / "grammars").glob("*.txt")):
        language = {"name": path.stem, "example": "", "grammar": ""}
        lines = []
        for line in path.read_text(encoding="utf-8").splitlines():
            if line.startswith("# name: "):
                language["name"] = line[8:]
            elif line.startswith("# try: "):
                language["example"] = line[7:]
            else:
                lines.append(line)
        language["grammar"] = "\n".join(lines).strip()
        found.append(language)
    return found


page = (HERE / "src" / "page.html").read_text(encoding="utf-8")
style = (HERE / "src" / "style.css").read_text(encoding="utf-8")
for font in ("spline-sans", "spline-sans-mono"):
    style = style.replace(f"{font}.woff2", "data:font/woff2;base64," + base64_of(HERE / "src" / f"{font}.woff2"))
data = json.dumps(languages(), ensure_ascii=False).replace("<", "\\u003c")
page = page.replace("/*LOGO*/", base64_of(ROOT.parent / "assets" / "logo.svg"))
page = page.replace("/*STYLE*/", style)
page = page.replace("/*SCRIPT*/", (HERE / "src" / "app.js").read_text(encoding="utf-8"))
page = page.replace("/*LANGUAGES*/", data).replace("/*ENGINE*/", compile_engine())
(HERE / "index.html").write_text(page, encoding="utf-8", newline="\n")
print(f"Wrote {HERE / 'index.html'} ({(HERE / 'index.html').stat().st_size // 1024} KB)")
