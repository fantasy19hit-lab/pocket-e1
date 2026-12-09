#!/usr/bin/env python3
"""Generate handcrafted cozy pixel-art 16x16 tiles, props,
characters, creatures, buildings, and item icons for Pocket-E1 Island Camping
(Sogou E1 320x320 pocket console).

Outputs:
  - src/mc_island_sprites.h  (0xAARRGGBB uint32_t tables)
  - preview/island_sheet.png (5x labeled inspection sheet for visual verification)
"""

import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "src"
PREVIEW_DIR = ROOT / "preview"

# Warm cozy pixel-art palette (RGBA)
# Uses warm deep-umber outlines ('K') instead of harsh pure black for cozy sunlit charm.
PAL = {
    ".": (0, 0, 0, 0),            # transparent
    "K": (48, 32, 26, 255),       # warm dark umber outline
    "X": (26, 30, 42, 255),       # crisp dark ink (eyes, deep details)
    "W": (255, 253, 245, 255),    # warm sunlit white
    "w": (228, 238, 242, 255),    # soft cool white / foam

    # Ocean & Freshwater blues/teals
    "D": (34, 94, 152, 255),      # deep ocean base
    "d": (26, 74, 128, 255),      # deep ocean shadow
    "B": (58, 134, 192, 255),     # ocean mid wave
    "b": (104, 184, 224, 255),    # ocean bright wave
    "A": (68, 186, 206, 255),     # tropical shallow water mid
    "a": (118, 222, 234, 255),    # shallow highlight / foam glow
    "C": (48, 152, 180, 255),     # shallow deeper edge
    "F": (76, 178, 238, 255),     # freshwater stream mid
    "f": (152, 224, 255, 255),    # freshwater sparkle

    # Warm golden sand & beach
    "S": (244, 214, 136, 255),    # warm golden sand base
    "s": (254, 232, 168, 255),    # sunlit sand highlight
    "Z": (222, 182, 102, 255),    # sand warm shadow / ripple
    "z": (196, 148, 76, 255),     # deeper sand speckle / shell shadow

    # Sunlit meadow grass & foliage
    "G": (108, 194, 78, 255),     # cozy sunlit meadow green
    "g": (140, 216, 94, 255),     # bright grass blade highlight
    "H": (82, 162, 62, 255),      # grass mid shadow
    "h": (54, 124, 52, 255),      # deep forest leaf shadow
    "L": (176, 232, 114, 255),    # sunny lime leaf tip
    "E": (42, 98, 46, 255),       # darkest canopy underside

    # Warm caramel wood, bark, straw, cabin planks
    "T": (236, 190, 104, 255),    # golden straw / hat highlight
    "t": (206, 150, 72, 255),     # warm tan / thatch mid
    "M": (166, 104, 52, 255),     # caramel wood mid
    "m": (198, 136, 76, 255),     # sunlit wood highlight
    "N": (122, 72, 36, 255),      # rich bark / log shadow
    "n": (84, 48, 24, 255),       # dark wood shadow / trunk crease

    # Warm stones & rocky cliff
    "U": (156, 158, 152, 255),    # warm stone mid
    "u": (196, 198, 188, 255),    # stone light highlight
    "V": (112, 116, 118, 255),    # stone shadow
    "v": (78, 84, 92, 255),       # deep stone crevice

    # Coral red, cozy roof tiles, crab, apples/berries
    "R": (236, 72, 62, 255),      # vivid coral/apple red
    "r": (255, 120, 102, 255),    # bright red highlight
    "Q": (178, 42, 42, 255),      # deep crimson shadow

    # Fire, sunset gold, grilled fish, glow
    "O": (250, 146, 44, 255),     # bright campfire orange
    "o": (218, 96, 28, 255),      # deep flame / roasted crust
    "Y": (255, 226, 86, 255),     # warm sunny yellow
    "y": (255, 248, 166, 255),    # bright flame core / butter light

    # Character skin, blush, blossoms, shell pink, lavender
    "P": (255, 214, 178, 255),    # warm peach skin highlight
    "p": (240, 182, 142, 255),    # peach skin shadow
    "k": (252, 146, 168, 255),    # rosy cheek / shell pink
    "I": (255, 194, 214, 255),    # pastel blossom pink
    "J": (184, 128, 236, 255),    # lavender flower / gem glow
    "j": (132, 76, 188, 255),     # deep violet shadow
}


def parse_grid(rows):
    assert len(rows) == 16, f"Expected 16 rows, got {len(rows)}"
    px = []
    for idx, row in enumerate(rows):
        assert len(row) == 16, f"Row {idx} len {len(row)} != 16: {row!r}"
        for ch in row:
            assert ch in PAL, f"Unknown palette char {ch!r} in row {idx}"
            px.append(PAL[ch])
    return px


def pack_u32_argb(rgba):
    r, g, b, a = rgba
    return (a << 24) | (r << 16) | (g << 8) | b


def write_png(path: Path, width: int, height: int, rgba_bytes: bytes):
    def chunk(tag: bytes, data: bytes) -> bytes:
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(rgba_bytes[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b"")
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


# ============================================================================
# 34 HANDCRAFTED 16x16 COZY ISLAND SPRITES
# ============================================================================

SPRITES = [
    # ---------- A. TERRAIN TILES (0..7) ----------
    ("WATER_DEEP_0", "深海0", [
        "DDDDDDDBBDDDDDDD",
        "DDDddDDDDDDddDDD",
        "DDBbbwDDDDDDDDDD",
        "DDDDDDDDDDDDdDDD",
        "DDDDDDDDDBBBDDDD",
        "DdDDDDDDBbbwBDDD",
        "DDDDDDDDDDDDDDDD",
        "DDDBBDDDDDDddDDD",
        "DDBbDDDDDDDDDDDD",
        "DDDDDDddDDDDDDDD",
        "DDDDDDDDDDDBBDDD",
        "DDDDBBDDDDbbwDDD",
        "DDDBbbwDDDDDDDDD",
        "DDDDDDDDDDDdDDDD",
        "DdDDDDDDDDDDDDDD",
        "DDDDDDddDDDDDDDD",
    ]),
    ("WATER_DEEP_1", "深海1", [
        "DDDDDDDDDBBDDDDD",
        "DDDDDddDDDDDDddD",
        "DDDDDBbbwDDDDDDD",
        "DdDDDDDDDDDDDDDD",
        "DDDDDDDDDDDBBDDD",
        "DDDDdDDDDDBbbwDD",
        "DDDDDDDDDDDDDDDD",
        "DDDDDBBDDDDDDddD",
        "DDDDBbDDDDDDDDDD",
        "DDDDDDDDddDDDDDD",
        "DBBDDDDDDDDDDDBB",
        "bbwDDDDDBBDDDDDD",
        "DDDDDDDBbbwDDDDD",
        "DDDDDDDDDDDDDdDD",
        "DDDdDDDDDDDDDDDD",
        "DDDDDDDDddDDDDDD",
    ]),
    ("WATER_SHALLOW", "浅海", [
        "AAAaaAAAAAAACAAA",
        "AAawwaAAAAAACAAA",
        "AAAAaAAAAAAAAAAA",
        "AAAAAAAAaaAAAAAA",
        "CAAAAAAawwaAAAAA",
        "CAAAAAAAAAAAAAAA",
        "AAAAaaAAAAAAAACA",
        "AAAaAaAAAAAAAACA",
        "AAAAAAAAAAAAaaAA",
        "ACAAAAAAAAAawwaA",
        "ACAAAAAAAAAAaAAA",
        "AAAAAAaaAAAAAAAA",
        "AAAAAawwaAAAAAAA",
        "CAAAAAAAAAAAAACA",
        "AAAaaAAAAAAAAACA",
        "AAAAAAAAAAAAAAAA",
    ]),
    ("SAND", "沙滩", [
        "SSSSssSSSSSSSSSS",
        "SSSsssSSSSZSSSSS",
        "SSSSSSSSSZZSSSSS",
        "SSZSSSSSSSSSSssS",
        "SSSSSSSSSSSSSssS",
        "SSSSSSssSSSSSSSS",
        "SSSSSSsSSSSSZSSS",
        "SZSSSSSSSSSZZSSS",
        "SZZSSSSSSSSSSSSS",
        "SSSSSSSZSSSSSSSS",
        "SSSSSSSSSSSSssSS",
        "SSssSSSSSSSSsSSS",
        "SSsSSSSZSSSSSSSS",
        "SSSSSSZZSSSSZSSS",
        "SSSSSSSSSSSSzSSS",
        "SSSSZSSSSSSSSSSS",
    ]),
    ("GRASS", "草地", [
        "GGGGGGgGGGGGGGGG",
        "GGHGGGgGGGGHGGGG",
        "GGHHGGGGGGHGGgGG",
        "GGGGGGGGGGGGGgGG",
        "GGGGgGGGGGGGGGGG",
        "GGGLgGGGHGGGGGGG",
        "GGGGHGGHHGGGGGGG",
        "GGGGGGGGGGGGGgGG",
        "GGHGGGGGGGGGLgGG",
        "GHHGGGGGGGGGGHGG",
        "GGGGGGGgGGGGGGGG",
        "GGGGGGgHGGGGGGGG",
        "GGgGGGGGGGGHGGGG",
        "GLgGGGGGGGHHGGGG",
        "GGHGGGGGGGGGGgGG",
        "GGGGGGGHGGGGGGGG",
    ]),
    ("GRASS_FLOWER", "繁花草地", [
        "GGGGGGgGGGGGGGGG",
        "GGHGGGGGGGWYGGGG",
        "GGHHGGGGGWYWGGGG",
        "GGGGGGGGGGWGGgGG",
        "GGGRRGGGGGHGGGGG",
        "GGRYYRGGGGGGGGGG",
        "GGGRRGGGGGGGGGGG",
        "GGGGHGGGGGGgGGGG",
        "GGGGGGGGGGgHGGGG",
        "GGGGGGGgGGGGGGGG",
        "GGHGGGGGGGGIIIGG",
        "GHHGGGGGGGIYYIGG",
        "GGGGgGGGGGGIIIGG",
        "GGGLgGGGGGGHGGGG",
        "GGGGHGGGGGGGGGGG",
        "GGGGGGGHGGGGGGGG",
    ]),
    ("STREAM", "淡水小溪", [
        "AAFFFFffffFFFFAA",
        "AFFFffWWffffFFFA",
        "AFFfffffFFfFFffA",
        "AFFFFfFFFFFFFffA",
        "AFFffWWFFFFffFFA",
        "AFFFffffFFffffFA",
        "AFFFFfFFFFFWWFFA",
        "AFFuUFFFFFFffFFA",
        "AFuVUFFffWWFFFFA",
        "AFFVVFFfffffFFFA",
        "AFFFFFFfFFFFFFFA",
        "AFFffWWFFFffFFFA",
        "AFFFffffFFfFFuUA",
        "AFFFFfFFFFFFuVUA",
        "AFFffWWFFFFFVVFA",
        "AAFFFFffffFFFFAA",
    ]),
    ("ROCK_SLOPE", "岩石坡", [
        "UUUUuuUUUUUUVVVU",
        "UUuuuUUUUUUVVvVU",
        "UUuUUVVUUUUUVVVU",
        "UUUUUVvVUUUUUUUU",
        "UVVUUUVVVUUUuuUU",
        "UvVUUUUUUUUuuuUU",
        "UVVVUUUUUUUuUUUU",
        "UUUUUUGgUUUUUVVU",
        "UUUUUUHGVVUUUvVU",
        "UUuuUUUUVvVUVVVU",
        "UuuuUUUUUVVVUUUU",
        "UUuUUUUUUUUUUUUU",
        "UUUUUUVVUUUUuuUU",
        "UVVUUUvVUUUuuuUU",
        "UvVUUUVVVUUUuUUU",
        "UVVVUUUUUUUUUVVU",
    ]),

    # ---------- B. NATURAL RESOURCES & PROPS (8..13) ----------
    ("PALM_TREE", "椰子树", [
        "....KKK..KKK....",
        "..KKLLGKKGLLKK..",
        ".KLgGGGKKGGGgLK.",
        "KLgGHHKLLKHHGgLK",
        "KHHhKGLggLGKhHHK",
        ".KKKGGHKKHGGKKK.",
        "..KGGhKKKKhGGK..",
        "..KhhKnmKmnKhhK.",
        "...KKKnMKMnKKK..",
        ".....KKmmKK.....",
        "......KnmNK.....",
        "......KMMmNK....",
        ".......KnmNK....",
        ".......KMMNK....",
        "......KnnNNnK...",
        "......KKKKKKK...",
    ]),
    ("FRUIT_TREE", "红果树", [
        "....KKKKKKKK....",
        "..KKgLLgLLgGKK..",
        ".KgLLGGGRRGGgGK.",
        "KgLGGRRGrRRGGLGK",
        "KLGGGrRQQQGGGGGK",
        "KGGRRGGGHGGGRRGK",
        "KGGQQGHHHHGGrRGK",
        "KGHGGGRRHHGGQQGK",
        "KHhHGGQQHHHhhHHK",
        ".KhhHHHHHHHHhhK.",
        "..KKhEEEEEEhKK..",
        "....KKNmmNKK....",
        ".....KNmmNK.....",
        ".....KnMNnK.....",
        "....KnnMMnnK....",
        "....KKKKKKKK....",
    ]),
    ("WOOD_PILE", "树枝木堆", [
        "................",
        "................",
        "................",
        "....KKKKKKKK....",
        "...KTTKmmMMNK...",
        "...KTtKMMmmNK...",
        "...KTTKNNNNNK...",
        "..KKKKKKKKKKKK..",
        ".KTTKmmMKTTKmMK.",
        ".KTtKMMmKTtKMMK.",
        ".KTTKNNNKTTKNNK.",
        "KKKKKKKKKKKKKKKK",
        "KTTKmmMKTTKmmMNK",
        "KTtKMMmKTtKMMmNK",
        "KTTKNNNKTTKNNNNK",
        ".KKKKKKKKKKKKKK.",
    ]),
    ("STONE_ORE", "大石头矿", [
        "................",
        "................",
        ".....KKKKKK.....",
        "...KKuuuuuuKK...",
        "..KuuWWuuUUUUK..",
        ".KuWWuuuuUUaUaK.",
        ".KuuuuUUUUaafUK.",
        "KuuuUUUUUUVfaVUK",
        "KuuUUUUUVVVVVVUK",
        "KUUUUUVVVvVVVVUK",
        "KUUUVVVvvVVVVVVK",
        "KUVVVVvvVVvvVVVK",
        ".KVVvvVVvvVVVVK.",
        ".KVVVVvvVVVVVVK.",
        "..KKvvvvvvvvKK..",
        "....KKKKKKKK....",
    ]),
    ("SHELL_BOTTLE", "贝壳漂流瓶", [
        "................",
        "..........KKK...",
        ".........KTTK...",
        ".........KffK...",
        "........KfaafK..",
        "..KKKK..KfWWfK..",
        ".KIIIIKKKfYYfK..",
        "KIWWkIIKfaYYafK.",
        "KIWkIkIKfaTTafK.",
        "KIIkIkIKfAAAAfK.",
        "KkkIkkIKfCAAACK.",
        ".KkkkkIKKCCCCK..",
        "..KKKKKK.KKKK...",
        "....KzzK........",
        ".....KK.........",
        "................",
    ]),
    ("FLOWER_BUSH", "五彩花丛", [
        "................",
        "....KKK..KKK....",
        "...KRrRKJWWJK...",
        "..KRrYRKJYYJK...",
        "..KRRRK.KJJJK...",
        ".KKGKKgKKGKKgK..",
        "KgLGGGgLGGGGgLK.",
        "KGGIIIGGGGRRGGK.",
        "KGIYYIGGGRYYRGK.",
        "KGGIIIGGGGRRGGK.",
        "KHGGGGHHHHGGGHK.",
        ".KHhhHHHHHHhhK..",
        "..KKhhEEEEhhKK..",
        "....KKKKKKKK....",
        "................",
        "................",
    ]),

    # ---------- C. CAMP BUILDINGS & RAFT (14..19) ----------
    ("FIRE_OFF", "熄灭篝火", [
        "................",
        "................",
        "................",
        "......KKKK......",
        "....KKNmmNKK....",
        "...KmmNKKNmmK...",
        "..KNNKmmMMKNNK..",
        "..KKKuuKKuuKKK..",
        ".KuuKmmNNmmKuuK.",
        ".KuVKNnKKnNKVuK.",
        ".KVVKKuuuuKKVVK.",
        "..KuuKuuuVKuuK..",
        "..KuVKKVVKKVuK..",
        "...KVVuuuuVVK...",
        "....KKVVVVKK....",
        "......KKKK......",
    ]),
    ("FIRE_ON_0", "燃烧篝火0", [
        ".......KK.......",
        "......KYYK......",
        ".....KOYyOK.....",
        "....KROyYORK....",
        "....KROyYORK....",
        "...KROOyyOORK...",
        "...KROYYYYORK...",
        "..KKROOyyOORKK..",
        ".KuuKQOYYOQKuuK.",
        ".KuVKnmQQmnKVuK.",
        ".KVVKKuuuuKKVVK.",
        "..KuuKuuuVKuuK..",
        "..KuVKKVVKKVuK..",
        "...KVVuuuuVVK...",
        "....KKVVVVKK....",
        "......KKKK......",
    ]),
    ("FIRE_ON_1", "燃烧篝火1", [
        "......KK...K....",
        ".....KYYK.KYK...",
        ".....KOyOK.K....",
        "....KROyYOK.....",
        "...KROyyYORK....",
        "...KROOyyOORK...",
        "...KROYYYYORK...",
        "..KKROOyyOORKK..",
        ".KuuKQOYYOQKuuK.",
        ".KuVKnmQQmnKVuK.",
        ".KVVKKuuuuKKVVK.",
        "..KuuKuuuVKuuK..",
        "..KuVKKVVKKVuK..",
        "...KVVuuuuVVK...",
        "....KKVVVVKK....",
        "......KKKK......",
    ]),
    ("SHELTER", "草棚庇护所", [
        ".......KK.......",
        ".....KKTTKK.....",
        "....KTTTTtTK....",
        "...KTTtTTttTK...",
        "..KTTtTTTTttTK..",
        ".KTTttTTTTtttTK.",
        "KTTttTTtTTTtttTK",
        "KtttTTTttTTttttK",
        "KKKKKKKKKKKKKKKK",
        ".KNmKnnnnnnKmNK.",
        ".KNmKnnXXnnKmNK.",
        ".KNmKnXXXXnKmNK.",
        ".KNmKnXXXXnKmNK.",
        ".KNmKnXXXXnKmNK.",
        ".KnnKnnXXnnKnnK.",
        ".KKKK......KKKK.",
    ]),
    ("CABIN", "星露谷小木屋", [
        "..........KKK...",
        ".......KKKVVVK..",
        ".....KKrRRKUVK..",
        "...KKrRRRRRKVK..",
        "..KrRRQQRRRRRK..",
        ".KrRRRRRQQRRRRK.",
        "KrRRQQRRRRRRQQRK",
        "KKKKKKKKKKKKKKKK",
        ".KmmMMmmMMmmMMK.",
        ".KMmKKYYKKMmMMK.",
        ".KmmKYyyYKmmMMK.",
        ".KMmKKYYKKmKKMK.",
        ".KmmMMmmMMKmmMK.",
        ".KMmMMmmMMKmnMK.",
        ".KNNNNNNNNKnnNK.",
        ".KKKKKKKKKKKKKK.",
    ]),
    ("RAFT", "海边大木筏", [
        ".......KK.......",
        "......KRRK......",
        "......KRRRK.....",
        "......KWWK......",
        ".....KWWBWK.....",
        "....KWWBBWWK....",
        "...KWWBBBBWWK...",
        "..KWWWWWWWWWWK..",
        "....KKKMMKKK....",
        ".KKKKKKKKKKKKKK.",
        "KmmNmmNmmNmmNmmK",
        "KTTNmmNmmNmmNTTK",
        "KmmNmmNmmNmmNmmK",
        "KMMNMMNMMNMMNMMK",
        "KnnNnnNnnNnnNnnK",
        ".KKKKKKKKKKKKKK.",
    ]),

    # ---------- D. PLAYER, CREATURES & AIRDROP (20..25) ----------
    ("PLAYER_IDLE", "小探险家站立", [
        "....KKKKKKKK....",
        "...KTTTTTTTTK...",
        "..KTTtTTTTtTTK..",
        ".KRRRRRRRRRRRRK.",
        "KTTTTtTTTTtTTTTK",
        ".KKKPPPPPPPPKKK.",
        "..KPPXPPPPXPPK..",
        "..KPPXPPPPXPPK..",
        "..KPkPPPPPPkPK..",
        "...KKPPPPPPKK...",
        "..KMKGGGGGGKMK..",
        "..KMKGgGGgGKMK..",
        "..KKKGGGGGGKKK..",
        "....KBBBBBBK....",
        "....KNNKKNNK....",
        "....KKKKKKKK....",
    ]),
    ("PLAYER_WALK", "小探险家迈步", [
        "...KKKKKKKKKK...",
        "..KTTTTTTTTTTK..",
        ".KTTtTTTTTTtTTK.",
        "KRRRRRRRRRRRRRRK",
        ".KKKPPPPPPPPKKK.",
        "..KPPXPPPPXPPK..",
        "..KPPXPPPPXPPK..",
        "..KPkPPPPPPkPK..",
        "...KKPPPPPPKK...",
        "..KMKGGGGGGKMK..",
        "..KMKGgGGgGKMK..",
        "..KKKGGGGGGKKK..",
        "...KBBBBBBBBK...",
        "...KNNKK..KK....",
        "...KKKK..KNNK...",
        ".........KKKK...",
    ]),
    ("FISH_SPOT_0", "鱼点冒泡0", [
        "................",
        "....KK..........",
        "...KWWK....KK...",
        "....KK....KffK..",
        "...........KK...",
        "......KKKKK.....",
        "....KKbbbbBKK...",
        "..KKbWWbbbBBBK..",
        ".KbbXbbbbBBBBK..",
        "KbbbbbbbbBBBKBK.",
        ".KbbbbBBBBBKBbK.",
        "..KKBBBBBBKKbBK.",
        "....KKKKKK..KK..",
        "..aa......aa....",
        "....aaaaaa......",
        "................",
    ]),
    ("FISH_SPOT_1", "鱼点冒泡1", [
        "..........KK....",
        ".........KWWK...",
        "...KK.....KK....",
        "..KffK..........",
        "...KK...........",
        ".....KKKKK......",
        "...KKbbbbBKK....",
        ".KKbWWbbbBBBK...",
        "KbbXbbbbBBBBK...",
        ".KbbbbbbbBBBKBK.",
        "..KbbbBBBBBKBbK.",
        "...KKBBBBBKKbBK.",
        ".....KKKKK..KK..",
        "...aa....aa.....",
        ".....aaaa.......",
        "................",
    ]),
    ("CRAB", "沙滩大红蟹", [
        "................",
        ".KKK........KKK.",
        "KRRrK......KrRRK",
        "KRRK..K..K..KRRK",
        "KRRrK.KX.XK.KrRK",
        ".KRRKKWKKWKKRRK.",
        "..KKRRRRRRRRKK..",
        ".KRRrRRRRRRrRRK.",
        "KRRrRRRRRRRRrRRK",
        "KRRRRRRRRRRRRRRK",
        ".KQRRRRRRRRRRQK.",
        "KQKQQRRRRRRQQKQK",
        "KQK.KQQQQQQK.KQK",
        ".K.KQK....KQK.K.",
        "...KK......KK...",
        "................",
    ]),
    ("AIRDROP", "学习空投箱", [
        "....KKKKKKKK....",
        "..KKRRWWWWWRKK..",
        ".KRRWWWRRWWWRRK.",
        "KRRWWWRRRRWWWRRK",
        "KKKKKKKKKKKKKKKK",
        ".K..K......K..K.",
        "..K..K....K..K..",
        "...K..KKKK..K...",
        "..KKKYYYYYYKKK..",
        "..KYmMMMMMMmYK..",
        "..KYMMGGGGMMYK..",
        "..KYMGLLGGMMYK..",
        "..KYMMGGGGMMYK..",
        "..KYmMMMMMMmYK..",
        "..KKKYYYYYYKKK..",
        "....KKKKKKKK....",
    ]),

    # ---------- E. UI ITEM & STATUS ICONS (26..33) ----------
    ("ICON_WOOD", "木头图标", [
        "................",
        "................",
        ".........KKKK...",
        ".......KKmTTTK..",
        ".....KKmmMKtTK..",
        "....KmmMMNKTTK..",
        "...KmmMMNmmKK...",
        "..KmmMMNmmMK....",
        ".KTTKMNmmMK.....",
        ".KTtTKMmmK......",
        ".KTTKMMmK.......",
        "..KKKnnK........",
        "....KKK.........",
        "................",
        "................",
        "................",
    ]),
    ("ICON_STONE", "石头图标", [
        "................",
        "................",
        ".....KKKKKK.....",
        "...KKuuuuuuKK...",
        "..KuuWWuuuuUUK..",
        ".KuWWuuuuUUUUVK.",
        ".KuuuuUUUUUVVVK.",
        "KuuuUUUUUVVVVVK.",
        "KuuUUUUVVVvVVVK.",
        "KUUUUVVVvvVVVVK.",
        ".KUVVVvvVVVVVK..",
        "..KKVVVVVVVKK...",
        "....KKKKKKK.....",
        "................",
        "................",
        "................",
    ]),
    ("ICON_FRUIT", "红果图标", [
        ".......KK.......",
        "......KNK.KKK...",
        ".......KKgLLgK..",
        "....KKKKKGGGKK..",
        "..KKrRRRRKKK....",
        ".KrWWrrrrRRRK...",
        ".KrWrrrrRRRRK...",
        "KrrrrRRRRRRRRK..",
        "KrrrRRRRRRRRQK..",
        "KrrrRRRRRRRQQK..",
        ".KrrRRRRRRQQK...",
        ".KRRRRRRRQQQK...",
        "..KQQRRRRQQK....",
        "...KKQQQQKK.....",
        ".....KKKK.......",
        "................",
    ]),
    ("ICON_FISH_RAW", "生鱼图标", [
        "................",
        "................",
        "......KKKKK.....",
        "....KKbbbbBKK...",
        "..KKbWWbbbBBBK..",
        ".KbbXbbbbBBBBK.K",
        "KbbbbbbbbBBBKBbK",
        "KbbbbWWbbBBBKBbK",
        ".KbbbbBBBBBKBbBK",
        "..KKBBBBBBKKBBK.",
        "....KKKKKK..KK..",
        "................",
        "................",
        "................",
        "................",
        "................",
    ]),
    ("ICON_CRAB", "螃蟹图标", [
        "................",
        ".KKK........KKK.",
        "KRRrK......KrRRK",
        "KRRK........KRRK",
        ".KRRK.KX.XK.KRRK",
        "..KKKRRRRRRKKK..",
        ".KRRrRRRRRRrRRK.",
        "KRRrRRRRRRRRrRRK",
        "KRRRRRRRRRRRRRRK",
        ".KQRRRRRRRRRRQK.",
        "KQK.KQQQQQQK.KQK",
        ".K.KQK....KQK.K.",
        "...KK......KK...",
        "................",
        "................",
        "................",
    ]),
    ("ICON_FISH_COOKED", "烤鱼图标", [
        ".....W....W.....",
        "....W....W......",
        "......KKKKK.....",
        "....KKOOOooKK...",
        "..KKOYYOOooOOK..",
        ".KOYyOOnOOnOOK.K",
        "KOYYOOOnOOnOKooK",
        "KOOOOOOnOOnOKooK",
        ".KOOOoOOOOoKKooK",
        "..KKoooooooKKoK.",
        ".KKmKKKKKK..KK..",
        "KmmK............",
        ".KK.............",
        "................",
        "................",
        "................",
    ]),
    ("ICON_WATER", "淡水壶图标", [
        "......KKKK......",
        ".....KTTTTK.....",
        "......KNNK......",
        ".....KFFFFK.....",
        "...KKFFFFFFKK...",
        "..KFFffFFFFFFK..",
        ".KFFfWWfFFFFFFK.",
        ".KFFfWffFFFFFBK.",
        ".KFFffffFFFFFBK.",
        ".KFFFFFFFFFFBBK.",
        ".KFFFFFFFFFBBBK.",
        "..KFFFFFFFBBBK..",
        "...KKBBBBBBKK...",
        ".....KKKKKK.....",
        "................",
        "................",
    ]),
    ("ICON_ENERGY", "精力图标", [
        "................",
        ".......KKKK.....",
        "......KYYYK.....",
        ".....KYyyYK.....",
        "....KYyyYK......",
        "...KYyyYKKKK....",
        "..KYYYYYYYYYK...",
        "..KKKKKYYyYK....",
        "......KYyYK.....",
        ".....KYYOK......",
        "....KYYOK.......",
        "...KYOK.........",
        "...KOK..........",
        "...KK...........",
        "................",
        "................",
    ]),
    ("ICON_LEAF", "椰叶图标", [
        "................",
        "........KKKKK...",
        "......KKLLLgGK..",
        ".....KLLGGgGGK..",
        "....KLGGHGGHHK..",
        "...KGGgKGGHHK...",
        "...KGGHGHGHK....",
        "..KGGHHKHHK.....",
        "..KGHhKHHK......",
        "..KhhKhhK.......",
        "..KKKnnK........",
        "...KNNK.........",
        "..KNNK..........",
        "..KKK...........",
        "................",
        "................",
    ]),
    ("ICON_HAMMER", "建造锤子", [
        "................",
        "......KKKKKK....",
        ".....KuuuuUUK...",
        "....KuWWuuuUVK..",
        "....KuuuuUUVVK..",
        "....KKKMMKKVVK..",
        "......KmmK.KK...",
        ".....KmmMK......",
        "....KmmMK.......",
        "...KmmMK........",
        "..KmmMK.........",
        ".KmmMK..........",
        ".KMMK...........",
        "..KK............",
        "................",
        "................",
    ]),
]


def generate_c_header():
    lines = [
        "#ifndef MC_ISLAND_SPRITES_H",
        "#define MC_ISLAND_SPRITES_H",
        "/* Auto-generated by tools/gen_island_sprites.py — DO NOT EDIT MANUALLY */",
        "#include <stdint.h>",
        "",
        "#define MC_ISL_SPR_W       16",
        "#define MC_ISL_SPR_H       16",
        "#define MC_ISL_SPR_PIXELS  (MC_ISL_SPR_W * MC_ISL_SPR_H)",
        f"#define MC_ISL_SPR_COUNT   {len(SPRITES)}",
        "",
        "typedef enum {",
    ]
    for idx, (enum_name, zh, _) in enumerate(SPRITES):
        lines.append(f"    MC_ISL_SPR_{enum_name} = {idx}, /* {zh} */")
    lines.extend([
        "} McIslandSpriteId;",
        "",
        "static const uint32_t MC_ISLAND_SPRITES[MC_ISL_SPR_COUNT][MC_ISL_SPR_PIXELS] = {",
    ])

    for enum_name, zh, grid in SPRITES:
        px = parse_grid(grid)
        lines.append(f"  /* {enum_name} ({zh}) */")
        lines.append("  { " + ", ".join(f"0x{pack_u32_argb(p):08X}u" for p in px) + " },")

    lines.extend([
        "};",
        "",
        "#endif /* MC_ISLAND_SPRITES_H */",
    ])

    SRC_DIR.mkdir(parents=True, exist_ok=True)
    (SRC_DIR / "mc_island_sprites.h").write_text("\n".join(lines) + "\n", encoding="utf-8")


def generate_preview_sheet():
    """Render all 34 16x16 sprites at 5x scale (80x80) on a cozy pixel island grid."""
    scale = 5
    cols = 8
    rows = (len(SPRITES) + cols - 1) // cols
    cell = 98
    pad = 18
    W = cols * cell + pad * 2
    H = rows * cell + pad * 2 + 24
    buf = bytearray(W * H * 4)

    def fill_rect(x0, y0, w, h, rgba):
        r, g, b, a = rgba
        for y in range(max(0, y0), min(H, y0 + h)):
            row = y * W * 4
            for x in range(max(0, x0), min(W, x0 + w)):
                i = row + x * 4
                buf[i : i + 4] = bytes((r, g, b, a))

    def blit_scaled(px, x0, y0, sc):
        for sy in range(16):
            for sx in range(16):
                r, g, b, a = px[sy * 16 + sx]
                if a == 0:
                    continue
                fill_rect(x0 + sx * sc, y0 + sy * sc, sc, sc, (r, g, b, 255))

    # Cozy dark-wood frame background
    fill_rect(0, 0, W, H, (42, 34, 28, 255))
    fill_rect(6, 6, W - 12, H - 12, (62, 48, 38, 255))

    # Section divider bars via card tint
    for idx, (enum_name, _, grid) in enumerate(SPRITES):
        c = idx % cols
        r = idx // cols
        cx = pad + c * cell
        cy = pad + 12 + r * cell

        # Pick background appropriate to sprite category so transparency reads clearly
        if idx < 8:
            border = (108, 194, 78, 255)
            bg = (36, 46, 52, 255)
        elif idx < 14:
            border = (244, 214, 136, 255)
            bg = (104, 178, 76, 255) if enum_name != "SHELL_BOTTLE" else (238, 206, 130, 255)
        elif idx < 20:
            border = (236, 130, 62, 255)
            bg = (70, 182, 202, 255) if enum_name == "RAFT" else (104, 178, 76, 255)
        elif idx < 26:
            border = (118, 212, 234, 255)
            if "FISH" in enum_name:
                bg = (68, 186, 206, 255)
            elif enum_name == "CRAB":
                bg = (244, 214, 136, 255)
            else:
                bg = (104, 178, 76, 255)
        else:
            border = (255, 218, 102, 255)
            bg = (48, 38, 34, 255)

        fill_rect(cx + 2, cy + 2, cell - 4, cell - 4, border)
        fill_rect(cx + 5, cy + 5, cell - 10, cell - 10, bg)
        px = parse_grid(grid)
        blit_scaled(px, cx + (cell - 16 * scale) // 2, cy + (cell - 16 * scale) // 2, scale)

    write_png(PREVIEW_DIR / "island_sheet.png", W, H, bytes(buf))


if __name__ == "__main__":
    generate_c_header()
    generate_preview_sheet()
    print(
        f"Generated {len(SPRITES)} cozy island 16x16 sprites -> "
        f"{SRC_DIR / 'mc_island_sprites.h'} & {PREVIEW_DIR / 'island_sheet.png'}"
    )
