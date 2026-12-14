#!/usr/bin/env python3
"""make_zh_bin.py -- 生成 ML 汉化用的卡上数据文件 ML/zh/zh.bin

输入：
  · 翻译表 TSV（英文<TAB>中文，来自 0wsz0/magic-lantern-chinese 的 translations/*.tsv）
  · Windows 字体 msyh.ttc（微软雅黑，CJK 覆盖全）
输出：
  · zh.bin：单文件，含「翻译表 + 三档字模」

二进制格式（little-endian，C 侧 zh.c 解析）：
  u32 magic 'ZH01'
  u32 n_cp            # 字形数（按码点升序）
  u32 cp_off          # u32 码点数组偏移
  u32 n_tiers         # 固定 3
  u32 tier_off[3]
  u8  tier_w[3], tier_h[3]
  u16 tier_stride[3]  # 每行字节数
  u32 n_tr
  u32 tr_idx_off      # {u32 key_off, u32 val_off} × n_tr，按 key 字典序
  u32 blob_off        # 字符串池（NUL 结尾）
  u32 total_size
"""

import os
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

TSV_FILES = [
    r"D:\work\ml\trans_src\strings_merged.tsv",
    r"D:\work\ml\trans_src\strings_todo_translated.tsv",
    r"D:\work\ml\trans_src\strings_todo3_translated.tsv",
    r"D:\work\ml\trans_src\extra_ui.tsv",
    r"D:\work\ml\trans_src\translated_clean.tsv",
]
FONT_PATH = r"C:\Windows\Fonts\msyh.ttc"
TIERS = [10, 18, 24, 32]      # 前三档对应行高 12/23/32；第 4 档专供顶部标签（更大）
OUT = r"D:\work\ml\zh-package\ML\zh\zh.bin"


def load_translations():
    table = {}
    for path in TSV_FILES:
        if not os.path.exists(path):
            print(f"  [跳过] 缺文件 {path}")
            continue
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\n")
                if not line:
                    continue
                parts = line.split("\t")
                if len(parts) < 2:
                    continue
                en, cn = parts[0], parts[1]
                if not en or not cn:
                    continue
                table[en] = cn
    return table


def render_tier(charset, size):
    """渲染一档字模，返回 (bitmaps dict cp->bytes, w, h, stride)

    关键：用 anchor="mm" 把字形墨迹居中在画布里，
    字号取 size*0.92，避免 CJK 字形的下缘超出画布被裁掉。
    """
    font = ImageFont.truetype(FONT_PATH, max(6, int(size * 0.80)), index=0)
    stride = (size + 7) // 8
    glyphs = {}
    for cp in charset:
        ch = chr(cp)
        img = Image.new("1", (size, size), 0)
        d = ImageDraw.Draw(img)
        d.text((size / 2, size / 2), ch, font=font, fill=1, anchor="mm")
        px = img.load()
        buf = bytearray(size * stride)
        for yy in range(size):
            for xx in range(size):
                if px[xx, yy]:
                    buf[yy * stride + xx // 8] |= 1 << (xx % 8)
        glyphs[cp] = bytes(buf)
    return glyphs, size, size, stride


def main():
    table = load_translations()
    if not table:
        print("  ✘ 没有翻译条目")
        return 1
    print(f"  翻译条目: {len(table)}")

    # 字符集 = 所有中文译文里出现的非 ASCII 字符
    chars = set()
    for cn in table.values():
        for ch in cn:
            if ord(ch) > 0x7F:
                chars.add(ord(ch))
    cps = sorted(chars)
    print(f"  字符集: {len(cps)} 个字形")

    # 渲染三档
    tiers = []
    for size in TIERS:
        g, w, h, stride = render_tier(cps, size)
        tiers.append((g, w, h, stride))
        print(f"  档 {size}px: {len(g)} 字形 × {stride}×{h} B")

    # 组装
    n_cp = len(cps)
    n_tr = len(table)

    # 计算各段偏移
    # 头部固定 64 字节：magic|n_cp|cp_off|n_tiers|tier_off[3]|w[3]|h[3]|stride[3]|n_tr|tr_idx_off|blob_off|reserved[2]|total
    hdr_size = 64
    cp_off = hdr_size
    tier_off0 = cp_off + 4 * n_cp
    tier_blobs = []
    off = tier_off0
    for g, w, h, stride in tiers:
        tier_blobs.append(off)
        off += stride * h * n_cp
    tr_idx_off = off
    blob_off = tr_idx_off + 8 * n_tr

    # 字符串池（key/value 都放这里）
    keys = sorted(table.keys())
    blob = bytearray()
    key_off = {}
    for k in keys:
        key_off[k] = blob_off + len(blob)
        blob += k.encode("utf-8") + b"\0"
    val_off = {}
    for k in keys:
        val_off[k] = blob_off + len(blob)
        blob += table[k].encode("utf-8") + b"\0"
    total = blob_off + len(blob)

    out = bytearray()
    out += struct.pack("<I", 0x5A483031)          # 'ZH01'
    out += struct.pack("<I", n_cp)
    out += struct.pack("<I", cp_off)
    out += struct.pack("<I", len(TIERS))
    for t in tier_blobs:
        out += struct.pack("<I", t)
    for g, w, h, stride in tiers:
        out += struct.pack("<B", w)
    for g, w, h, stride in tiers:
        out += struct.pack("<B", h)
    for g, w, h, stride in tiers:
        out += struct.pack("<H", stride)
    out += struct.pack("<I", n_tr)
    out += struct.pack("<I", tr_idx_off)
    out += struct.pack("<I", blob_off)
    out += struct.pack("<I", total)  # 偏移 60，C 侧按这里读

    # 码点表
    for cp in cps:
        out += struct.pack("<I", cp)
    # 字模
    for g, w, h, stride in tiers:
        for cp in cps:
            out += g[cp]
    # 翻译索引
    for k in keys:
        out += struct.pack("<II", key_off[k], val_off[k])
    # 字符串池
    out += blob

    assert len(out) == total, f"尺寸不符: {len(out)} != {total}"
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "wb") as f:
        f.write(out)
    print(f"  ✔ 输出 {OUT}  ({len(out)/1024:.1f} KB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
