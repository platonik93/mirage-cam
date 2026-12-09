# Mirage Cam

[Cactus Compute's Mirage](https://huggingface.co/Cactus-Compute/mirage) (51.3M params, 21.6 MB, Apache-2.0) running fully in the browser with the phone's front and back cameras.

**Live page:** https://platonik93.github.io/mirage-cam/

- Engine: Cactus 4.0.0 WASM (`cactus.js` + `cactus.wasm`), model `mirage.cact`, both from pinned Hugging Face revisions and SHA-256 verified, then cached for offline use.
- Inference runs in a Web Worker on the device; no frames or results leave the phone.
- Snap and Live modes, lens switching, torch, boxes, masks, OCR, relations, reasoning, raw JSON.
- Expect ~2–3 s per frame: browser WASM on CPU, not the NPU path behind Cactus's 74 ms figure.

`python embed.py` builds `mirage-cam-offline.html` with the engine and weights base64-embedded (~33 MB), for a page that never touches the network.

## Native engine (Termux) — ~25× faster

The browser build runs Cactus's WASM engine on one CPU thread (~2–3 s/frame). For native speed, run Cactus's official `android-arm64` engine on the phone and let the page talk to it on localhost:

1. Install **Termux** from F-Droid or GitHub (not the Play Store build).
2. In Termux: `curl -fsSL https://platonik93.github.io/mirage-cam/native/setup-termux.sh | bash`
3. Leave Termux running, open the page in Chrome, allow the "apps on this device" prompt. The badge shows **Native**.

Next time: `~/mirage-native/run.sh`. (`THREADS=n` is honoured only by engine builds that export `cactus_set_threads`; v4.0.0 for Android does not.)

The script installs clang, downloads `libcactus.a` + `cactus.h` (Cactus v4.0.0, pinned revision, checked against Cactus's `manifest.json`) and `mirage.cact` (SHA-256 checked), scans the library for NPU code paths and prints what it finds, then builds `native/mirage-serve.c`, a ~200-line server bound to 127.0.0.1 only.

Settings → Engine: **Auto** (native when running, browser otherwise, re-checks every 15 s), **Native only**, or **Browser only**. If the native server stops mid-session, Auto falls back to the browser engine.

API: `GET /health`; `POST /describe` with raw RGB body and headers `X-Width`, `X-Height`, optional percent-encoded `X-Options` (cactus_describe JSON), `X-Language`, `X-Keywords`. Returns Mirage JSON; `X-Ms` = inference time.
