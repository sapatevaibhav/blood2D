#!/usr/bin/env bash
set -euo pipefail

# Fetch the Khronos Vulkan validation layer binary for Android arm64-v8a into
# build/vk-validation/arm64-v8a/ (ignored by Git, never bundled in normal builds).
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${VULKAN_VALIDATION_VERSION:-1.4.370.0}"
CACHE_DIR="$ROOT_DIR/build/vk-validation"
OUT_DIR="$CACHE_DIR/arm64-v8a"
LAYER_PATH="$OUT_DIR/libVkLayer_khronos_validation.so"
ZIP_PATH="$CACHE_DIR/android-binaries-$VERSION.zip"
URL="https://github.com/KhronosGroup/Vulkan-ValidationLayers/releases/download/vulkan-sdk-$VERSION/android-binaries-$VERSION.zip"
EXPECTED_ZIP_SHA256="fc64f2a2276d78fbc77b9b35fe186d6ac835ff2585a89305d9b2d2c5eff63bf2"

if [[ -f "$LAYER_PATH" ]]; then
  echo "OK: Vulkan validation layer already cached at $LAYER_PATH"
  exit 0
fi

mkdir -p "$CACHE_DIR" "$OUT_DIR"
if [[ ! -f "$ZIP_PATH" ]]; then
  echo "Fetching Vulkan-ValidationLayers $VERSION from GitHub..."
  tmp="$ZIP_PATH.part"
  curl -fL --retry 3 --retry-delay 2 -o "$tmp" "$URL"
  if [[ "$VERSION" == "1.4.370.0" ]]; then
    actual="$(sha256sum "$tmp" | awk '{print $1}')"
    if [[ "$actual" != "$EXPECTED_ZIP_SHA256" ]]; then
      rm -f "$tmp"
      echo "ERROR: SHA-256 mismatch for $ZIP_PATH (got $actual)" >&2
      exit 1
    fi
  fi
  mv "$tmp" "$ZIP_PATH"
fi

python3 - "$ZIP_PATH" "$LAYER_PATH" <<'PY'
import pathlib, sys, zipfile

zip_path = pathlib.Path(sys.argv[1])
out_path = pathlib.Path(sys.argv[2])
with zipfile.ZipFile(zip_path) as zf:
    matches = [
        n for n in zf.namelist()
        if n.endswith("libVkLayer_khronos_validation.so")
        and ("arm64-v8a" in n or "aarch64" in n)
    ]
    if not matches:
        available = "\n  ".join(zf.namelist()[:40])
        sys.exit(f"ERROR: arm64-v8a validation layer not found in {zip_path}\n  {available}")
    with zf.open(matches[0]) as src, open(out_path, "wb") as dst:
        while True:
            chunk = src.read(1 << 20)
            if not chunk:
                break
            dst.write(chunk)
print(f"Extracted {matches[0]} -> {out_path}")
PY

chmod +x "$LAYER_PATH"
rm -f "$ZIP_PATH"
echo "OK: Vulkan validation layer ready at $LAYER_PATH"
