#!/usr/bin/env bash
# Collect a built libtdjson into artifacts/ with versioned names and checksums.
#
#   ./pack-artifacts.sh [--from DIR] [--tag linux-x86_64]
#
# Names artefacts after the TDLib commit and layer so a downloaded library can
# be traced back to the patch that produced it.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PKG_ROOT="$(cd "$HERE/.." && pwd)"
ARTIFACTS="$PKG_ROOT/artifacts"

TD_COMMIT="105481a3da3668e68ee12973dc60541ec013036a"
TD_VERSION="1.8.67"
TD_LAYER="230"

FROM="${FROM:-$PKG_ROOT/build/td-build}"
TAG=""

while [ $# -gt 0 ]; do
  case "$1" in
    --from) FROM="$2"; shift 2 ;;
    --tag) TAG="$2"; shift 2 ;;
    -h|--help) sed -n '2,8p' "$0"; exit 0 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done

die() { echo "error: $*" >&2; exit 1; }

[ -d "$FROM" ] || die "$FROM does not exist; run build-tdlib.sh first"

lib=$(find "$FROM" -maxdepth 2 \( -name 'libtdjson.dylib' -o -name 'libtdjson.so*' -o -name 'tdjson.dll' \) 2>/dev/null | head -1)
[ -n "$lib" ] || die "no libtdjson in $FROM"

if [ -z "$TAG" ]; then
  case "$(uname -s)-$(uname -m)" in
    Darwin-arm64) TAG="macos-arm64" ;;
    Darwin-x86_64) TAG="macos-x86_64" ;;
    Linux-x86_64) TAG="linux-x86_64" ;;
    Linux-aarch64) TAG="linux-aarch64" ;;
    *) TAG="$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m)" ;;
  esac
fi

base="${lib##*/}"
case "$base" in
  libtdjson.dylib) ext=".dylib" ;;
  libtdjson.so|libtdjson.so.*) ext=".so" ;;
  tdjson.dll) ext=".dll" ;;
  *) die "unexpected library name: $base" ;;
esac
target="$ARTIFACTS/libtdjson-${TD_VERSION}-layer${TD_LAYER}-${TAG}${ext}"
mkdir -p "$ARTIFACTS"
cp "$lib" "$target"

# trim symbols; a release libtdjson is ~40MB before stripping
if command -v strip >/dev/null && [ "$(uname -s)" != "Darwin" ]; then
  strip --strip-unneeded "$target" 2>/dev/null || true
fi

echo "==> $target ($(du -h "$target" | cut -f1))"
echo "    tdlib $TD_VERSION, layer $TD_LAYER, commit ${TD_COMMIT:0:12}"

cd "$ARTIFACTS"
sums=$(find . -maxdepth 1 -name 'libtdjson-*' ! -name '*.sum' -exec basename {} \; | sort)
: > SHA256SUMS
for f in $sums; do
  if command -v sha256sum >/dev/null; then
    sha256sum "$f" >> SHA256SUMS
  else
    shasum -a 256 "$f" >> SHA256SUMS
  fi
done

echo "==> SHA256SUMS"
cat SHA256SUMS
