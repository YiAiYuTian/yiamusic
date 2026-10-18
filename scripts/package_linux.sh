#!/usr/bin/env bash
# yiamusic Linux 运行时打包：只生成可执行程序 tar.gz（不含 deb / dev 包）
#
# 依赖（Ubuntu/Debian）：
#   sudo apt install build-essential cmake ninja-build pkg-config \
#        libsdl3-dev libsdl3-ttf-dev libavformat-dev libavcodec-dev \
#        libavutil-dev libswresample-dev libswscale-dev libfreetype-dev \
#        libdbus-1-dev glslang-tools
#
# 插件开发包统一用：cmake --install build/<preset> --prefix <dir> --component dev
#
# 用法：
#   scripts/package_linux.sh [preset] [version]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PRESET="${1:-linux-gcc}"
VERSION="${2:-$(sed -n 's/^    VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt" | head -1)}"
BUILD="$ROOT/build/$PRESET"
STAGE="$ROOT/build/linux-pkg"
OUT="$ROOT/dist"
ARCH="$(uname -m)"

echo "==> configure ($PRESET, version $VERSION)"
cmake --preset "$PRESET"

echo "==> build"
cmake --build --preset "$PRESET"

echo "==> test"
ctest --test-dir "$BUILD" --output-on-failure

echo "==> install runtime"
rm -rf "$STAGE"
cmake --install "$BUILD" --prefix "$STAGE/runtime/yiamusic" --component runtime
mkdir -p "$OUT"

echo "==> 运行时 tar.gz"
tar -C "$STAGE/runtime" -czf "$OUT/yiamusic-${VERSION}-linux-${ARCH}.tar.gz" yiamusic

echo
echo "完成，产物："
ls -lh "$OUT/yiamusic-${VERSION}-linux-${ARCH}.tar.gz"
echo
echo "插件开发包：cmake --install $BUILD --prefix <目录> --component dev"
