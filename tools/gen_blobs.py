#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 agents/ 下的二进制生成 C 数组头文件（generated/*_blob.h）。

GUI 会把注入器、Agent 等二进制直接嵌进 exe，运行时再释放到目标机器上。
重新编译过 agents/ 里的文件后需要执行本脚本，再编译 GUI。
"""

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_DIR = os.path.join(ROOT, "generated")

# (输入文件, 输出头文件, C 数组名)
TARGETS = [
    ("agents/loader32.exe",      "loader_blob.h",      "loader_blob"),
    ("agents/inject.exe",        "inject_blob.h",      "inject_blob"),
    ("agents/inject64.exe",      "inject64_blob.h",    "inject64_blob"),
    ("agents/push3012.dll",      "push3012_blob.h",    "push3012_blob"),
    ("agents/push3012_64.dll",   "push3012_64_blob.h", "push3012_64_blob"),
    ("agents/nofullscreen.dll",   "nofullscreen_blob.h", "nofullscreen_blob"),
]


def emit(src_path, dst_path, name):
    with open(src_path, "rb") as f:
        data = f.read()
    with open(dst_path, "w", encoding="ascii", newline="\n") as f:
        f.write("/* auto-generated from %s -- do not edit */\n" % os.path.basename(src_path))
        f.write("static const unsigned char %s[] = {" % name)
        for i, b in enumerate(data):
            if i:
                f.write(",")
            if i % 24 == 0:
                f.write("\n    ")
            f.write(str(b))
        f.write("\n};\n")
        f.write("static const unsigned int %s_len = %d;\n" % (name, len(data)))
    return len(data)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    missing = [src for src, _, _ in TARGETS if not os.path.isfile(os.path.join(ROOT, src))]
    if missing:
        for m in missing:
            sys.stderr.write("[!] 缺少文件: %s\n" % m)
        sys.stderr.write("[!] 请先编译 agents/，或恢复仓库中预编译的二进制。\n")
        return 1

    for src, dst, name in TARGETS:
        size = emit(os.path.join(ROOT, src), os.path.join(OUT_DIR, dst), name)
        print("[+] %-24s -> generated/%-24s %d 字节" % (src, dst, size))
    return 0


if __name__ == "__main__":
    sys.exit(main())
