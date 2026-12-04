#!/usr/bin/env bash
# IFIT DebugTools 构建脚本（Linux 交叉编译）
#
#   默认：只编译 GUI（使用 generated/ 里已经生成好的 blob 头文件）
#   ./build.sh agents ：先重新编译 agents/ 里的 32 位组件（需要 JDK 8 头文件），
#                       再生成 blob、编译 GUI
#
# 依赖：
#   i686-w64-mingw32-gcc        （必须）
#   x86_64-w64-mingw32-gcc      （可选，用于 64 位注入器/Agent）
#   python3                     （重新生成 blob 时需要）
#   JDK 8                       （重新编译 push3012 时需要 include/jni.h、jvmti.h）
#
# 可用环境变量覆盖：
#   CC        默认 i686-w64-mingw32-gcc
#   CC64      默认 x86_64-w64-mingw32-gcc
#   JDK8      默认取 java 安装目录（含 include/）

set -euo pipefail
cd "$(dirname "$0")"

CC="${CC:-i686-w64-mingw32-gcc}"
CC64="${CC64:-x86_64-w64-mingw32-gcc}"

if ! command -v "$CC" >/dev/null 2>&1; then
  echo "[!] 找不到 $CC，请先安装 mingw-w64（32 位交叉编译器）" >&2
  exit 1
fi

build_agents() {
  echo "[*] 编译 agents（32 位）..."
  "$CC" -O2 -Wall -o agents/inject.exe src/inject.c
  "$CC" -O2 -Wall -DLHOST=\"127.0.0.1\" -DLPORT=4444 \
        -o agents/loader32.exe src/win_loader.c -lws2_32
  "$CC" -O2 -Wall -shared -o agents/nofullscreen.dll src/nofullscreen.c -luser32

  local jdk="${JDK8:-}"
  if [ -z "$jdk" ] && command -v javac >/dev/null 2>&1; then
    jdk="$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")"
  fi
  if [ -n "$jdk" ] && [ -f "$jdk/include/jni.h" ]; then
    echo "[*] 使用 JDK 头文件：$jdk"
    "$CC" -O2 -Wall -shared -o agents/push3012.dll src/push3012.c \
          -Iinclude -I"$jdk/include" -lws2_32
  else
    echo "[!] 未找到 JDK 8，保留仓库中预编译的 agents/push3012.dll"
  fi

  if command -v "$CC64" >/dev/null 2>&1; then
    echo "[*] 编译 64 位组件..."
    "$CC64" -O2 -Wall -o agents/inject64.exe src/inject.c
    if [ -n "$jdk" ] && [ -f "$jdk/include/jni.h" ]; then
      "$CC64" -O2 -Wall -shared -o agents/push3012_64.dll src/push3012.c \
              -Iinclude -I"$jdk/include" -lws2_32
    fi
  else
    echo "[!] 没有 $CC64，保留仓库中预编译的 64 位组件"
  fi
}

if [ "${1:-}" = "agents" ]; then
  build_agents
fi

if command -v python3 >/dev/null 2>&1; then
  python3 tools/gen_blobs.py
else
  echo "[!] 没有 python3，使用 generated/ 中现有的 blob 头文件"
fi

echo "[*] 编译 GUI ..."
"$CC" -O2 -Wall -mwindows -Iinclude -Igenerated \
      -o IFIT_DebugTools.exe \
      src/win_gui.c src/util.c src/net.c src/shell.c src/server.c \
      src/local.c src/ui.c \
      -lws2_32 -lgdi32 -luser32 -lole32 -lshell32 -liphlpapi \
      -lcomdlg32 -lcomctl32

echo "[+] 完成：$(pwd)/IFIT_DebugTools.exe"
