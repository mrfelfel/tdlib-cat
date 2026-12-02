#!/usr/bin/env bash
# Build the tdlib-cat patched TDLib (layer 230) from a clean upstream checkout.
#
#   ./scripts/build-tdlib.sh [--src DIR] [--build DIR] [--jobs N] [--static]
#
# Produces libtdjson.{dylib,so} and, with --static, the static archives.
# Requires cmake, git, a C++17 compiler, php and openssl on PATH. The first
# build compiles ~2000 files; later runs only rebuild what changed.
#
# Configure-time overrides (all optional; the values below are the defaults
# compiled into the library):
#   SELF_HOSTED_DC_HOST, SELF_HOSTED_DC_PORT, SELF_HOSTED_DC_ID,
#   SELF_HOSTED_API_ID, SELF_HOSTED_API_HASH
# Extra CMake flags may be passed in CMAKE_ARGS, e.g. an OpenSSL prefix on
# macOS: CMAKE_ARGS="-DOPENSSL_ROOT_DIR=$(brew --prefix openssl)".

set -euo pipefail

TD_COMMIT="105481a3da3668e68ee12973dc60541ec013036a"
TD_LAYER="230"
TD_REPO="${TD_REPO:-https://github.com/tdlib/td.git}"

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PKG_ROOT="$(cd "$HERE/.." && pwd)"
PATCH_FILE="$PKG_ROOT/patch/tdlib-selfhosted.patch"

SRC_DIR="${SRC_DIR:-$PKG_ROOT/build/td}"
BUILD_DIR="${BUILD_DIR:-$PKG_ROOT/build/td-build}"
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
TARGETS=(tdjson)

while [ $# -gt 0 ]; do
  case "$1" in
    --src) SRC_DIR="$2"; shift 2 ;;
    --build) BUILD_DIR="$2"; shift 2 ;;
    --jobs|-j) JOBS="$2"; shift 2 ;;
    --tdjson-only) TARGETS=(tdjson); shift ;;
    --static) TARGETS=(tdjson tdjson_static); shift ;;
    -h|--help) sed -n '2,16p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done

die() { echo "error: $*" >&2; exit 1; }

for tool in cmake git php openssl; do
  command -v "$tool" >/dev/null || die "'$tool' is required but not on PATH"
done

# ---------------------------------------------------------------- source tree
if [ ! -d "$SRC_DIR/.git" ]; then
  echo "==> fetching tdlib @ ${TD_COMMIT:0:12} into $SRC_DIR"
  mkdir -p "$SRC_DIR"
  git -C "$SRC_DIR" init --quiet
  git -C "$SRC_DIR" remote add origin "$TD_REPO" 2>/dev/null ||
    git -C "$SRC_DIR" remote set-url origin "$TD_REPO"
fi

echo "==> checking out ${TD_COMMIT:0:12}"
# A shallow fetch by commit keeps CI fast; fall back to full history for
# servers that refuse to serve an arbitrary reachable SHA.
git -C "$SRC_DIR" fetch --quiet --depth 1 origin "$TD_COMMIT" 2>/dev/null ||
  git -C "$SRC_DIR" fetch --quiet origin
git -C "$SRC_DIR" checkout --quiet "$TD_COMMIT"
git -C "$SRC_DIR" clean -qfdx -- ':!td/generate/auto'

# ------------------------------------------------------------------- the patch
layer=$(sed -n 's/.*MTPROTO_LAYER *= *\([0-9]*\).*/\1/p' "$SRC_DIR/td/telegram/Version.h")
[ "$layer" = "$TD_LAYER" ] || die "expected layer $TD_LAYER at $TD_COMMIT, found '${layer:-?}'"

if grep -q SELF_HOSTED_DC_HOST "$SRC_DIR/td/telegram/net/ConnectionCreator.cpp" 2>/dev/null; then
  echo "==> patch already applied"
else
  echo "==> applying $(basename "$PATCH_FILE")"
  patch -p1 -d "$SRC_DIR" --batch --forward < "$PATCH_FILE"
fi

# ---------------------------------------------------------------- cmake config
cmake_args=(
  -DCMAKE_BUILD_TYPE=Release
  -DTD_ENABLE_LTO=OFF
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
)
for var in SELF_HOSTED_DC_HOST SELF_HOSTED_DC_PORT SELF_HOSTED_DC_ID \
           SELF_HOSTED_API_ID SELF_HOSTED_API_HASH; do
  if [ -n "${!var:-}" ]; then
    cmake_args+=("-D$var=${!var}")
  fi
done
if [ -n "${CMAKE_ARGS:-}" ]; then
  # shellcheck disable=SC2206  # CMAKE_ARGS is intentionally word-split
  cmake_args+=(${CMAKE_ARGS})
fi

echo "==> configuring in $BUILD_DIR"
cmake -S "$SRC_DIR" -B "$BUILD_DIR" "${cmake_args[@]}"

# ---------------------------------------------------------------------- build
echo "==> building ${TARGETS[*]} with $JOBS jobs"
cmake --build "$BUILD_DIR" --target "${TARGETS[@]}" -j "$JOBS"

echo
echo "==> artefacts in $BUILD_DIR"
find "$BUILD_DIR" -maxdepth 1 \( -name 'libtdjson*' -o -name 'libtd*.a' \) -exec ls -lh {} \;
