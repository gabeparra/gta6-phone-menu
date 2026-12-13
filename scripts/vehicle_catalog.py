"""Validate the PS5 model facts and emit the phone's immutable menu tables."""

import csv
import re
import sys
from pathlib import Path

# Four road groups on the first page after Vehicle Actions, then two full pages.
GROUPS = (
    ("City Cars", (0, 1)),
    ("Coupes", (3,)),
    ("Sports & Super", (6, 7)),
    ("Muscle & Retro", (4, 5)),
    ("SUVs", (2,)),
    ("Pickups", (28, 29)),
    ("Off-Road & ATVs", (9,)),
    ("Two Wheels", (8, 13)),
    ("Vans & Buses", (12, 17)),
    ("Work & Freight", (10, 11, 20)),
    ("Emergency", (18,)),
    ("Watercraft", (14,)),
    ("Helicopters", (15,)),
    ("Planes", (16,)),
)
BY_CLASS = {cls: name for name, classes in GROUPS for cls in classes}
# A quad can have a work class. A plane can have a military class.
BY_TYPE = {1: "Planes", 2: "Off-Road & ATVs", 5: "Helicopters",
           7: "Two Wheels", 8: "Two Wheels", 9: "Watercraft", 10: "Watercraft"}


def joaat(text):
    x = 0
    for b in text:
        x = (x + b) * 1025 & 0xffffffff
        x ^= x >> 6
    x = x * 9 & 0xffffffff
    return ((x ^ (x >> 11)) * 32769) & 0xffffffff


MASK = (1 << 64) - 1


def rot(x, n):
    x &= MASK
    return ((x << n) | (x >> (64 - n))) & MASK


def mix(x):
    x = (x ^ (x >> 33)) * 0xff51afd7ed558ccd & MASK
    x = (x ^ (x >> 33)) * 0xc4ceb9fe1a85ec53 & MASK
    return x ^ (x >> 33)


def hash64(text):
    """First lane of MurmurHash3 x64/128, seed zero, for model IDs up to 16 bytes."""
    if not 1 <= len(text) <= 16:
        raise ValueError("expected 1 to 16 model bytes")
    a, b = 0x87c37b91114253d5, 0x4cf5ad432745937f
    x = rot(int.from_bytes(text[:8], "little") * a, 31) * b & MASK
    y = rot(int.from_bytes(text[8:], "little") * b, 33) * a & MASK
    if len(text) == 16:
        x = (rot(x, 27) * 5 + 0x52dce729) & MASK
        y = ((rot(y, 31) + x) * 5 + 0x38495ab5) & MASK
    x, y = x ^ len(text), y ^ len(text)
    x = (x + y) & MASK
    return (mix(x) + mix((x + y) & MASK)) & MASK


def generate(stream):
    groups = {name: [] for name, _ in GROUPS}
    seen = set()
    for line, row in enumerate(csv.DictReader(stream), 2):
        name, label = row["model"], row["label"]
        model = name.encode("ascii")
        key = int(row["hash64"], 16)
        if not re.fullmatch(r"[a-z0-9_]{1,16}", name) or key in seen or not key:
            raise ValueError(f"line {line}: invalid or duplicate model {name}")
        if not re.fullmatch(r"[A-Za-z0-9 ]{1,20}", label) or label.lower().replace(" ", "") != name.replace("_", ""):
            raise ValueError(f"line {line}: invalid phone label for {name}")
        if hash64(model) != key or joaat(model) != int(row["joaat"], 16):
            raise ValueError(f"line {line}: model hashes disagree for {name}")
        kind, cls = int(row["type"]), int(row["class"])
        group = BY_CLASS.get(cls) if kind == 0 else BY_TYPE.get(kind)
        if not group or int(row["seats"]) <= 0:
            raise ValueError(f"line {line}: no supported vehicle group or seats for {name}")
        groups[group].append((name, label, key, int(kind in (1, 5))))
        seen.add(key)

    categories, entries = [], []
    for index, (group, models) in enumerate(groups.items()):
        if not models:
            raise ValueError(f"empty group: {group}")
        categories.append(f'    {{ "{group}", {len(entries)}, {len(models)} }},')
        for _, label, key, aircraft in sorted(models):
            entries.append(f'    {{ {len(entries)+1}, {index}, {aircraft}, UINT64_C(0x{key:016x}), "{label}" }},')
    return "\n".join(["static const VehicleGroup groups[] = {", *categories, "};",
                      "static const VehicleEntry entries[] = {", *entries, "};", ""])


if __name__ == "__main__":
    with open(sys.argv[1], newline="", encoding="ascii") as source:
        Path(sys.argv[2]).write_text(generate(source), encoding="ascii")
