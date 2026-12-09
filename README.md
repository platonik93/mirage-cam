# Mirage Cam

[Cactus Compute's Mirage](https://huggingface.co/Cactus-Compute/mirage) (51.3M params, 21.6 MB, Apache-2.0) running fully in the browser with the phone's front and back cameras.

**Live page:** https://platonik93.github.io/mirage-cam/

- Engine: Cactus 4.0.0 WASM (`cactus.js` + `cactus.wasm`), model `mirage.cact`, both from pinned Hugging Face revisions and SHA-256 verified, then cached for offline use.
- Inference runs in a Web Worker on the device; no frames or results leave the phone.
- Snap and Live modes, lens switching, torch, boxes, masks, OCR, relations, reasoning, raw JSON.
- Expect ~2–3 s per frame: browser WASM on CPU, not the NPU path behind Cactus's 74 ms figure.

`python embed.py` builds `mirage-cam-offline.html` with the engine and weights base64-embedded (~33 MB), for a page that never touches the network.
