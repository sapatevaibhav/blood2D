#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
GAME_DIR="${1:-$ROOT_DIR/examples/moving-hero}"
GAME_DIR="$(cd "$GAME_DIR" && pwd)"

BLOOD_BIN="${BLOOD_BIN:-$HOME/.blood/bin/blood}"
export ANDROID_HOME="${ANDROID_HOME:-/opt/android-sdk}"
export ANDROID_NDK_HOME="${ANDROID_NDK_HOME:-$ANDROID_HOME/ndk/28.2.13676358}"
GLSLC="$ANDROID_NDK_HOME/shader-tools/linux-x86_64/glslc"

if [[ ! -f "$GAME_DIR/package.blood" ]]; then
  echo "ERROR: $GAME_DIR/package.blood not found" >&2
  exit 1
fi

# Parse package.blood (`name`) and optional info.json.
read_config() {
  python3 - "$GAME_DIR" <<'PY'
import json, pathlib, re, sys

game_dir = pathlib.Path(sys.argv[1])
pkg_text = (game_dir / "package.blood").read_text()
m_pkg = re.search(r'\bname\s*:\s*"([^"]+)"', pkg_text)
if not m_pkg:
    sys.exit("ERROR: package.blood missing `name`")
pkg_name = m_pkg.group(1)

vals = {
    "PKG_NAME": pkg_name,
    "APP_NAME": pkg_name,
    "APP_ID": f"dev.blood2d.{re.sub(r'[^a-z0-9]', '', pkg_name.lower()) or 'app'}",
    "VERSION_NAME": "0.1.0",
    "VERSION_CODE": "1",
    "ORIENTATION": "portrait",
    "RENDERER": "vulkan",
    "PRESENT_MODE": "mailbox",
    "ICON": "",
    "MIN_SDK": "28",
    "DEBUG_HUD": "false",
    "CUSTOM_FRAG": "",
    "CUSTOM_GLES3_FRAG": "",
}

info_path = game_dir / "info.json"
if info_path.exists():
    data = json.loads(info_path.read_text())
    if not isinstance(data, dict):
        sys.exit("ERROR: info.json must be a JSON object")
    mapping = {
        "app_name": "APP_NAME",
        "app_id": "APP_ID",
        "version_name": "VERSION_NAME",
        "version_code": "VERSION_CODE",
        "orientation": "ORIENTATION",
        "renderer": "RENDERER",
        "present_mode": "PRESENT_MODE",
        "icon": "ICON",
        "min_sdk": "MIN_SDK",
        "debug_hud": "DEBUG_HUD",
    }
    for json_key, env_key in mapping.items():
        if json_key in data and data[json_key] is not None:
            v = data[json_key]
            vals[env_key] = ("true" if v else "false") if isinstance(v, bool) else str(v)
    cs = data.get("custom_shader")
    if isinstance(cs, dict):
        if cs.get("frag"):
            vals["CUSTOM_FRAG"] = str(cs["frag"])
        if cs.get("gles3_frag"):
            vals["CUSTOM_GLES3_FRAG"] = str(cs["gles3_frag"])

vals["RENDERER"] = vals["RENDERER"].lower()
if vals["RENDERER"] not in ("vulkan", "gles3", "auto"):
    sys.exit(f"ERROR: invalid renderer '{vals['RENDERER']}' in info.json (expected vulkan, gles3, or auto)")

vals["PRESENT_MODE"] = vals["PRESENT_MODE"].lower()
if vals["PRESENT_MODE"] not in ("mailbox", "fifo"):
    sys.exit(f"ERROR: invalid present_mode '{vals['PRESENT_MODE']}' in info.json (expected mailbox or fifo)")

if int(vals["MIN_SDK"]) < 28:
    sys.exit(f"ERROR: min_sdk={vals['MIN_SDK']} is below Blood android-arm64 floor (28)")

for k, v in vals.items():
    print(f"{k}={v}")
PY
}

CFG_OUT="$(read_config)"
while IFS='=' read -r k v; do
  case "$k" in
    PKG_NAME) PKG_NAME="$v" ;;
    APP_NAME) APP_NAME="$v" ;;
    APP_ID) APP_ID="$v" ;;
    VERSION_NAME) VERSION_NAME="$v" ;;
    VERSION_CODE) VERSION_CODE="$v" ;;
    ORIENTATION) ORIENTATION="$v" ;;
    RENDERER) RENDERER="$v" ;;
    PRESENT_MODE) PRESENT_MODE="$v" ;;
    ICON) ICON="$v" ;;
    MIN_SDK) MIN_SDK="$v" ;;
    DEBUG_HUD) DEBUG_HUD="$(echo "$v" | tr '[:upper:]' '[:lower:]')" ;;
    CUSTOM_FRAG) CUSTOM_FRAG="$v" ;;
    CUSTOM_GLES3_FRAG) CUSTOM_GLES3_FRAG="$v" ;;
  esac
done <<< "$CFG_OUT"

# Allow CLI overrides via BLOOD2D_RENDERER and BLOOD2D_PRESENT_MODE
RENDERER="${BLOOD2D_RENDERER:-$RENDERER}"
case "$RENDERER" in
  vulkan|gles3|auto) ;;
  *) echo "ERROR: invalid BLOOD2D_RENDERER='$RENDERER'" >&2; exit 1 ;;
esac
PRESENT_MODE="${BLOOD2D_PRESENT_MODE:-$PRESENT_MODE}"
case "$PRESENT_MODE" in
  mailbox|fifo) ;;
  *) echo "ERROR: invalid BLOOD2D_PRESENT_MODE='$PRESENT_MODE' (expected mailbox or fifo)" >&2; exit 1 ;;
esac

echo "== Blood2D Build Config =="
echo "  game:        $GAME_DIR ($PKG_NAME)"
echo "  app:         $APP_NAME ($APP_ID) v$VERSION_NAME ($VERSION_CODE)"
echo "  renderer:    $RENDERER (present: $PRESENT_MODE)"
echo "  orientation: $ORIENTATION | minSdk: $MIN_SDK"

# Optional game-local launcher icon staged outside tracked runtime/android/res.
rm -rf "$ROOT_DIR/build/android-res"
if [[ -n "$ICON" ]]; then
  ICON_SRC="$GAME_DIR/$ICON"
  if [[ ! -f "$ICON_SRC" ]]; then
    echo "ERROR: icon '$ICON' in info.json not found at $ICON_SRC" >&2
    exit 1
  fi
  mkdir -p "$ROOT_DIR/build/android-res/mipmap-nodpi"
  cp "$ICON_SRC" "$ROOT_DIR/build/android-res/mipmap-nodpi/blood2d_custom_icon.png"
  echo "  icon:        $ICON"
fi

ANDROID_MAIN="$ROOT_DIR/runtime/android/app/src/main"
mkdir -p "$ROOT_DIR/build" "$ROOT_DIR/generated" "$ANDROID_MAIN/jniLibs/arm64-v8a"

# Clean and stage this game's offline-packed assets into the framework host (never committed to Git).
rm -rf "$ANDROID_MAIN/assets"
mkdir -p "$ANDROID_MAIN/assets"
PACK_ARGS=(--assets "$GAME_DIR/assets" --out "$ANDROID_MAIN/assets" --allow-missing)
if [[ -f "$GAME_DIR/info.json" ]]; then
  PACK_ARGS+=(--config "$GAME_DIR/info.json")
fi
python3 "$ROOT_DIR/tools/pack-assets.py" "${PACK_ARGS[@]}"

# Compile Blood cdylib + generate C header.
# When the game lives outside this workspace, invoke `blood build` from its directory.
BUILD_CWD="$ROOT_DIR"
if [[ "$GAME_DIR" != "$ROOT_DIR" && "$GAME_DIR" != "$ROOT_DIR/"* ]]; then
  BUILD_CWD="$GAME_DIR"
fi
(cd "$BUILD_CWD" && "$BLOOD_BIN" build "$PKG_NAME" \
  --target android-arm64 \
  --emit cdylib \
  --emit-header "$ROOT_DIR/generated/game.h" \
  -o "$ROOT_DIR/build/libblood_game.so")

cp "$ROOT_DIR/build/libblood_game.so" "$ANDROID_MAIN/jniLibs/arm64-v8a/libblood_game.so"

# Optionally bundle the Khronos validation layer into debug APKs for `blood2d validate`.
if [[ "${BLOOD2D_VULKAN_VALIDATION:-0}" == "1" ]]; then
  VALIDATION_LAYER="$ROOT_DIR/build/vk-validation/arm64-v8a/libVkLayer_khronos_validation.so"
  if [[ ! -f "$VALIDATION_LAYER" ]]; then
    echo "ERROR: missing $VALIDATION_LAYER (run tools/fetch-vulkan-validation.sh)" >&2
    exit 1
  fi
  cp "$VALIDATION_LAYER" "$ANDROID_MAIN/jniLibs/arm64-v8a/libVkLayer_khronos_validation.so"
  echo "  validation:  bundled VK_LAYER_KHRONOS_validation"
else
  if [[ -f "$ANDROID_MAIN/jniLibs/arm64-v8a/libVkLayer_khronos_validation.so" ]]; then
    # Avoid AGP Zipflinger leaving dead ~27 MB holes inside an existing debug APK container.
    rm -f "$ROOT_DIR/runtime/android/app/build/outputs/apk/debug/app-debug.apk"
  fi
  rm -f "$ANDROID_MAIN/jniLibs/arm64-v8a/libVkLayer_khronos_validation.so"
fi

# Stage optional GLES3 custom fragment shader when configured in info.json.
if [[ -n "$CUSTOM_GLES3_FRAG" ]]; then
  GLES3_SRC="$GAME_DIR/$CUSTOM_GLES3_FRAG"
  if [[ ! -f "$GLES3_SRC" ]]; then
    echo "ERROR: custom_shader.gles3_frag not found: $GLES3_SRC" >&2
    exit 1
  fi
  mkdir -p "$ANDROID_MAIN/assets/shaders"
  cp "$GLES3_SRC" "$ANDROID_MAIN/assets/shaders/custom.gles3.frag"
  echo "  shader:      staged $CUSTOM_GLES3_FRAG (GLES 3.0)"
fi

# Compile Vulkan SPIR-V shader headers only when Vulkan is enabled.
if [[ "$RENDERER" == "vulkan" || "$RENDERER" == "auto" ]]; then
  SHADER_DIR="$ANDROID_MAIN/cpp/shaders"
  "$GLSLC" -fshader-stage=vert "$SHADER_DIR/batch.vert" -o "$ROOT_DIR/build/batch.vert.spv"
  "$GLSLC" -fshader-stage=frag "$SHADER_DIR/batch.frag" -o "$ROOT_DIR/build/batch.frag.spv"
  CUSTOM_SPV=""
  if [[ -n "$CUSTOM_FRAG" ]]; then
    CUSTOM_SRC="$GAME_DIR/$CUSTOM_FRAG"
    if [[ ! -f "$CUSTOM_SRC" ]]; then
      echo "ERROR: custom_shader.frag not found: $CUSTOM_SRC" >&2
      exit 1
    fi
    CUSTOM_SPV="$ROOT_DIR/build/custom.frag.spv"
    "$GLSLC" -fshader-stage=frag "$CUSTOM_SRC" -o "$CUSTOM_SPV"
    echo "  shader:      compiled $CUSTOM_FRAG (Vulkan SPIR-V)"
  fi
  python3 - "$ROOT_DIR/build/batch.vert.spv" "$ROOT_DIR/build/batch.frag.spv" "$ROOT_DIR/generated/vulkan_shaders.h" "$CUSTOM_SPV" <<'PY'
import pathlib, struct, sys

vert = pathlib.Path(sys.argv[1]).read_bytes()
frag = pathlib.Path(sys.argv[2]).read_bytes()
custom_path = sys.argv[4] if len(sys.argv) > 4 else ""

def emit(name, data):
    words = struct.unpack(f"<{len(data)//4}I", data)
    lines = [f"static const uint32_t {name}[] = {{"]
    for i in range(0, len(words), 8):
        chunk = ", ".join(f"0x{w:08x}u" for w in words[i:i+8])
        lines.append(f"    {chunk},")
    lines.append("};")
    return "\n".join(lines)

parts = [
    "#pragma once",
    "#include <stdint.h>",
    "",
    emit("kBatchVertSpv", vert),
    "",
    emit("kBatchFragSpv", frag),
    "",
]
if custom_path:
    parts.append("#define BLOOD2D_HAS_CUSTOM_SHADER 1")
    parts.append(emit("kCustomFragSpv", pathlib.Path(custom_path).read_bytes()))
    parts.append("")
else:
    parts.append("#define BLOOD2D_HAS_CUSTOM_SHADER 0")
    parts.append("")
pathlib.Path(sys.argv[3]).write_text("\n".join(parts))
PY
fi

# Emit Gradle properties file read by callers (or pass directly on Gradle CLI).
cat > "$ROOT_DIR/generated/android.properties" <<EOF
blood2d.pkgName=$PKG_NAME
blood2d.appName=$APP_NAME
blood2d.appId=$APP_ID
blood2d.versionName=$VERSION_NAME
blood2d.versionCode=$VERSION_CODE
blood2d.orientation=$ORIENTATION
blood2d.minSdk=$MIN_SDK
blood2d.renderer=$RENDERER
blood2d.presentMode=$PRESENT_MODE
blood2d.debugHud=$DEBUG_HUD
EOF

echo "OK: staged libblood_game.so, generated/game.h, packed assets/ (manifest.json + atlases), and generated/android.properties"
