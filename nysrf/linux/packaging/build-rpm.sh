#!/bin/sh
# build-rpm.sh —— 在 Linux 上一键出 RPM
#
# 依赖（Fedora / RHEL / CentOS）：
#   sudo dnf install -y rpm-build gcc-c++ cmake pkgconf-pkg-config fcitx5-devel gtk3-devel
# （Debian/Ubuntu 可用 alien 或改用 deb 打包，本脚本只做 RPM）
#
# 用法：
#   ./build-rpm.sh              # 从当前仓库直接打
#   ./build-rpm.sh --tarball    # 先打源码包再 rpmbuild -ta（推荐，可复现）
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
VER=$(sed -n 's/^Version:[[:space:]]*//p' "$HERE/nysrf.spec" | head -1)
[ -n "$VER" ] || { echo "读不到 Version"; exit 1; }

echo "=== nysrf $VER Linux RPM 构建 ==="

# 环境自检
for c in rpmbuild cmake g++; do
  command -v "$c" >/dev/null 2>&1 || { echo "缺少 $c，请先安装 rpm-build / cmake / gcc-c++"; exit 2; }
done
pkg-config --exists fcitx5core || echo "警告：没找到 fcitx5core，插件会跳过"
pkg-config --exists gtk+-3.0   || echo "警告：没找到 gtk+-3.0，候选窗会跳过"

TOPDIR=${HOME}/rpmbuild
mkdir -p "$TOPDIR"/{SOURCES,SPECS,BUILD,RPMS,SRPMS}

if [ "$1" = "--tarball" ]; then
  echo "--- 打源码包 ---"
  STAGE=$(mktemp -d)
  mkdir -p "$STAGE/nysrf-$VER"
  # 只带构建必需的东西
  cp -a "$ROOT/linux"        "$STAGE/nysrf-$VER/"
  cp -a "$ROOT/server"       "$STAGE/nysrf-$VER/"
  cp -a "$ROOT/ime"          "$STAGE/nysrf-$VER/"
  cp -a "$ROOT/data"         "$STAGE/nysrf-$VER/"
  cp -a "$ROOT/themes"       "$STAGE/nysrf-$VER/" 2>/dev/null || true
  cp -a "$ROOT/LICENSE"      "$STAGE/nysrf-$VER/" 2>/dev/null || true
  tar -C "$STAGE" -czf "$TOPDIR/SOURCES/nysrf-$VER.tar.gz" "nysrf-$VER"
  cp "$HERE/nysrf.spec" "$TOPDIR/SPECS/"
  rm -rf "$STAGE"
  echo "--- rpmbuild -ta ---"
  rpmbuild -ta "$TOPDIR/SOURCES/nysrf-$VER.tar.gz"
else
  echo "--- 直接构建 ---"
  rpmbuild -bb "$HERE/nysrf.spec" \
    --define "_sourcedir $ROOT" \
    --define "_builddir $(mktemp -d)"
fi

echo
echo "=== 产物 ==="
find "$TOPDIR/RPMS" -name "nysrf-*.rpm" -newermt '-10 minutes' -print 2>/dev/null \
  || find "$TOPDIR/RPMS" -name "nysrf-*.rpm" -print
echo
echo "安装：  sudo rpm -Uvh <上面列出的 rpm>"
echo "启用：  fcitx5-remote -r  然后 fcitx5-configtool 里添加「nysrf 拼音」"
