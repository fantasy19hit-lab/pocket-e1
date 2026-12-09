#!/usr/bin/env python3
"""Scan all C/H sources in mc-e1/src for every Unicode character and ensure tools/gen_font.swift includes 100% of them."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "src"
GEN_SWIFT = ROOT / "tools" / "gen_font.swift"

chars = set()
for p in list(SRC.glob("*.c")) + list(SRC.glob("*.h")):
    if p.name == "mc_font.h":
        continue
    text = p.read_text(encoding="utf-8")
    for s in re.findall(r'"([^"\\]*(?:\\.[^"\\]*)*)"', text):
        for ch in s:
            if ord(ch) >= 128:
                chars.add(ch)

# Also include every non-ASCII glyph appearing in local story album/track filenames!
stories_dir = ROOT / "assets" / "stories"
if stories_dir.exists():
    for sp in stories_dir.rglob("*"):
        for ch in sp.name:
            if ord(ch) >= 128:
                chars.add(ch)

swift_text = GEN_SWIFT.read_text(encoding="utf-8")
m = re.search(r'let baseChars = """(.*?)"""', swift_text, flags=re.S)
assert m, "Cannot find baseChars literal in gen_font.swift"
base_literal = m.group(1)
# Also ensure common dynamic story/playlist characters are covered
extra = "事儿杂集章篇王公主骑士冒险魔法宝藏城堡晚安睡前童话绘本科学百科音乐歌单喜爱收藏推荐热门儿歌诗词成语"
chars.update(extra)
missing = sorted(ch for ch in chars if ch not in base_literal)
if missing:
    print(f"Adding {len(missing)} missing glyphs to gen_font.swift: {''.join(missing)}")
    marker = '，。！？：；、（）【】·…—+-×%°★☆'
    assert marker in swift_text
    swift_text = swift_text.replace(marker, marker + "\n" + "".join(missing))
    GEN_SWIFT.write_text(swift_text, encoding="utf-8")
else:
    print("All non-ASCII characters in src/*.{c,h} are already covered in baseChars!")
