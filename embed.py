#!/usr/bin/env python3
"""Bake the Cactus WASM engine and Mirage weights into one self-contained HTML file.

Usage:  python embed.py [index.html] [mirage-cam-offline.html]

Downloads the three pinned files from Hugging Face, checks each SHA-256 against
the values in index.html, and inlines them as base64 so the page never needs the
network. Output is ~33 MB. Serve it over HTTPS or localhost: the camera API
refuses plain http:// and most file:// pages on Android.
"""
import base64, hashlib, re, sys, urllib.request

src = sys.argv[1] if len(sys.argv) > 1 else "index.html"
dst = sys.argv[2] if len(sys.argv) > 2 else "mirage-cam-offline.html"
html = open(src, encoding="utf-8").read()

engine = re.search(r"const ENGINE='([^']+)'", html).group(1)
model = re.search(r"const MODEL='([^']+)'", html).group(1)
shas = dict(re.findall(r"\{key:'(\w+)',url:[^,]+,sha:'([0-9a-f]{64})'\}", html))
urls = {"js": engine + "/cactus.js", "wasm": engine + "/cactus.wasm", "cact": model}

blocks = []
for key, url in urls.items():
    print(f"downloading {key} …", flush=True)
    data = urllib.request.urlopen(url).read()
    digest = hashlib.sha256(data).hexdigest()
    if digest != shas[key]:
        sys.exit(f"checksum mismatch for {key}: {digest}")
    print(f"  {len(data)/1e6:.1f} MB, sha256 ok")
    b64 = base64.b64encode(data).decode("ascii")
    blocks.append(f'<script type="application/octet-stream" id="mirage-embed-{key}">{b64}</script>')

marker = "<!--MIRAGE_EMBED-->"
if marker not in html:
    sys.exit("marker <!--MIRAGE_EMBED--> not found (already embedded?)")
open(dst, "w", encoding="utf-8").write(html.replace(marker, "\n".join(blocks)))
print(f"wrote {dst}")
