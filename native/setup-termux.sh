#!/data/data/com.termux/files/usr/bin/bash
# Mirage Cam native engine for Android (Termux).
#   curl -fsSL https://platonik93.github.io/mirage-cam/native/setup-termux.sh | bash
# Builds a small localhost server around Cactus's official android-arm64 engine
# (libcactus.a) and starts it. Re-run any time; downloads are cached and verified.
set -euo pipefail

DIR="$HOME/mirage-native"
SITE="https://platonik93.github.io/mirage-cam/native"
REV="1a028f5a3972b67dd8d8752f882113d475e7ec4c"   # Cactus engine v4.0.0
ENG="https://huggingface.co/Cactus-Compute/cactus/resolve/$REV/releases/4.0.0"
MODEL_URL="https://huggingface.co/Cactus-Compute/mirage/resolve/76c1e9e53381aca8fc3843c636216c96ff220122/mirage.cact"
MODEL_SHA="${MODEL_SHA:-4249a0f7515272ff76b9414bec17d7e7daf84b15b66c7fb4f17fce1e66f9f237}"
PORT="${PORT:-8787}"

say() { printf '\033[1;32m==>\033[0m %s\n' "$*"; }
die() { printf '\033[1;31mxx\033[0m %s\n' "$*" >&2; exit 1; }

[ "$(uname -m)" = "aarch64" ] || die "this needs a 64-bit ARM phone (got $(uname -m))"
command -v pkg >/dev/null || die "run this inside Termux (install it from F-Droid or GitHub, not the Play Store)"

say "Installing compiler (clang) and curl"
pkg install -y clang curl >/dev/null

mkdir -p "$DIR" && cd "$DIR"

fetch() { # url file
  if [ ! -s "$2" ]; then
    curl -fL --retry 3 --progress-bar -o "$2.part" "$1" && mv "$2.part" "$2"
  fi
}

say "Downloading Cactus engine v4.0.0 (android-arm64) and the Mirage model"
fetch "$ENG/manifest.json" manifest.json
fetch "$ENG/android-arm64/libcactus.a" libcactus.a
fetch "$ENG/android-arm64/cactus.h" cactus.h
fetch "$MODEL_URL" mirage.cact
curl -fsSL -o mirage-serve.c "$SITE/mirage-serve.c"

say "Verifying checksums"
h=$(sha256sum libcactus.a | cut -d' ' -f1)
grep -q "$h" manifest.json || { rm -f libcactus.a; die "libcactus.a does not match Cactus's manifest (deleted; re-run to retry)"; }
grep -q "$(sha256sum cactus.h | cut -d' ' -f1)" manifest.json || echo "   note: cactus.h not listed in the manifest (header only, continuing)"
[ "$(sha256sum mirage.cact | cut -d' ' -f1)" = "$MODEL_SHA" ] || { rm -f mirage.cact; die "mirage.cact checksum mismatch (deleted; re-run)"; }

say "Checking the engine for NPU code paths"
NPU=$(grep -a -o -i -E 'libQnn[A-Za-z0-9_]*\.so|Qnn(Htp|Interface|Backend)[A-Za-z0-9_]*|ANeuralNetworks[A-Za-z0-9_]*|hexagon[A-Za-z0-9_]*|libLiteRt[A-Za-z0-9_]*|TfLite[A-Za-z]*Delegate|libenn[A-Za-z0-9_]*' libcactus.a | sort -u | head -12 || true)
if [ -n "$NPU" ]; then
  echo "   NPU-related symbols found in libcactus.a:"; echo "$NPU" | sed 's/^/     /'
else
  echo "   none found: this public build runs Mirage on the CPU (NEON), not the NPU"
fi

say "Building mirage-serve"
clang -O2 -c mirage-serve.c -o mirage-serve.o
FLAGS="-lm"
for attempt in 1 2 3 4 5; do
  if clang++ -O2 mirage-serve.o libcactus.a -o mirage-serve $FLAGS 2> link.log; then break; fi
  added=""
  grep -q -E '__kmpc|omp_get' link.log && [[ $FLAGS != *fopenmp* ]] && added="$added -fopenmp"
  grep -q '__android_log' link.log && [[ $FLAGS != *-llog* ]] && added="$added -llog"
  grep -q -E 'ANeuralNetworks' link.log && [[ $FLAGS != *neuralnetworks* ]] && added="$added -lneuralnetworks"
  grep -q -E 'dlopen|dlsym' link.log && [[ $FLAGS != *-ldl* ]] && added="$added -ldl"
  grep -q -E 'AHardwareBuffer|ANativeWindow' link.log && [[ $FLAGS != *-landroid* ]] && added="$added -landroid"
  [ -n "$added" ] || { cat link.log | head -40; die "link failed; send the lines above to Claude"; }
  FLAGS="$FLAGS$added"; say "  retrying link with:$added"
done
[ -x mirage-serve ] || { head -40 link.log; die "link failed"; }

cat > run.sh <<EOF
#!/data/data/com.termux/files/usr/bin/bash
cd "$DIR"
command -v termux-wake-lock >/dev/null && termux-wake-lock || true
exec ./mirage-serve mirage.cact \${PORT:-$PORT} \${THREADS:-0}
EOF
chmod +x run.sh

say "Done. Starting the engine (next time just run: ~/mirage-native/run.sh)"
echo "   Leave Termux running, switch to Chrome and open https://platonik93.github.io/mirage-cam/"
echo "   Allow the 'apps on this device' prompt; the status pill will say Native."
exec bash ./run.sh
