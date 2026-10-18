#!/usr/bin/env bash
# yiamusic Linux 打包：运行时 tar.gz + 插件开发包 tar.gz + .deb
#
# 依赖（Ubuntu/Debian）：
#   sudo apt install build-essential cmake ninja-build pkg-config \
#        libsdl3-dev libsdl3-ttf-dev libavformat-dev libavcodec-dev \
#        libavutil-dev libswresample-dev libswscale-dev libfreetype-dev libdbus-1-dev \
#        glslang-tools dpkg-dev
#
# 用法：
#   scripts/package_linux.sh [preset] [version]
#   scripts/package_linux.sh linux-gcc 1.1.1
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

echo "==> install runtime / dev 组件"
rm -rf "$STAGE"
cmake --install "$BUILD" --prefix "$STAGE/runtime" --component runtime
cmake --install "$BUILD" --prefix "$STAGE/dev" --component dev
mkdir -p "$OUT"

echo "==> 运行时 tar.gz"
tar -C "$STAGE/runtime" -czf "$OUT/yiamusic-${VERSION}-linux-${ARCH}.tar.gz" .

echo "==> 插件开发包 tar.gz"
tar -C "$STAGE/dev" -czf "$OUT/yiamusic-${VERSION}-dev-linux-${ARCH}.tar.gz" .

echo "==> .deb（CPack，自动计算依赖）"
if command -v cpack >/dev/null 2>&1; then
    cpack --config "$BUILD/CPackConfig.cmake" -G DEB -B "$OUT" \
          -D CPACK_COMPONENTS_ALL=runtime \
          -D CPACK_PACKAGE_VERSION="$VERSION" || {
        echo "CPack 生成 deb 失败（常见原因：缺少 dpkg-shlibdeps 或运行时库）" >&2
        exit 1
    }
else
    echo "未找到 cpack，跳过 deb" >&2
fi

echo
echo "完成，产物："
ls -lh "$OUT"
