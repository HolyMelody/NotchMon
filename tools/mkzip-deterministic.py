#!/usr/bin/env python3
# mkzip-deterministic.py —— 确定性 zip 打包（替代 7z a -tzip）
# 用法：python tools/mkzip-deterministic.py <源目录> <包内顶层目录名> <输出.zip>
# 与 7z 的差别（正是 5.10.26 两次构建 portable.zip 字节不同的原因）：
#   · 条目按路径字典序写入，不依赖遍历顺序；
#   · 时间戳固定为 2026-12-21 00:00:00（dos date/time），不写 NTFS extra field（无 atime/ctime）；
#   · 权限位固定：文件 0x20（DOS 归档）、目录 0x10（DOS 目录），create_system=0；
#   · 压缩固定 deflate level 9，目录条目 STORED 空体；无注释、无额外字段。
import os
import sys
import zipfile

FIXED = (2026, 12, 21, 0, 0, 0)


def main():
    if len(sys.argv) != 4:
        sys.stderr.write("usage: mkzip-deterministic.py <src_dir> <top_name> <out.zip>\n")
        return 2
    src, top, out = sys.argv[1], sys.argv[2], sys.argv[3]
    entries = []
    for dirpath, dirnames, filenames in os.walk(src):
        dirnames.sort()
        rel_dir = os.path.relpath(dirpath, src).replace("\\", "/")
        if rel_dir != ".":
            entries.append((rel_dir + "/", None))
        for fn in sorted(filenames):
            rel = os.path.relpath(os.path.join(dirpath, fn), src).replace("\\", "/")
            entries.append((rel, os.path.join(dirpath, fn)))
    entries.sort(key=lambda e: e[0])
    tmp = out + ".tmp"
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel, path in entries:
            arc = top + "/" + rel
            zi = zipfile.ZipInfo(arc, FIXED)
            zi.create_system = 0
            zi.extra = b""
            zi.comment = b""
            if path is None:
                zi.external_attr = 0x10
                z.writestr(zi, b"", compress_type=zipfile.ZIP_STORED)
            else:
                zi.external_attr = 0x20
                with open(path, "rb") as f:
                    data = f.read()
                z.writestr(zi, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    os.replace(tmp, out)
    print("entries=%d out=%s" % (len(entries), out))
    return 0


if __name__ == "__main__":
    sys.exit(main())