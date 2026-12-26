"""Optional local audit of the Beta 0.11 constants against the supplied reference pair."""
from pathlib import Path
import re
import struct
import sys


# Each address is the instruction containing the operand, before the call.
SITES = {
    "RVA_VEH_APPEARANCE": 0x63A17, "RVA_ITEM_INDEX_PTR": 0x6444D,
    "RVA_ITEM_BASE_PTR": 0x64457, "RVA_ITEM_VTABLE": 0x644DF,
    "RVA_PED_POOL_PTR": 0x6A462, "RVA_PED_STATES_PTR": 0x6A389,
    "RVA_PED_COMPONENT": 0x5C065, "RVA_BLIP_POOL_PTR": 0x98604,
    "RVA_CAM_FORWARD": 0x1909A, "NAT_REMOVE_VEH_ITEM": 0x63BB1,
    "NAT_GUARD_INVINCIBLE": 0x6A70C, "NAT_POLICE_IGNORE": 0x0E0C4,
    "NAT_SET_GRADING": 0x0503C, "NAT_GRADING_STRENGTH": 0x05052,
    "NAT_CLEAR_GRADING": 0x0501A, "NAT_CREATE_CAM": 0x9E0B1,
    "NAT_CAM_EXISTS": 0x9E0C1, "NAT_CAM_RENDERING": 0x9AE70,
    "NAT_CAM_ACTIVE": 0x9E2F9, "NAT_RENDER_CAMS": 0x9E321,
    "NAT_DESTROY_CAM": 0x9AEB0, "NAT_CAM_ATTACH": 0x9E21C,
    "NAT_CAM_POINT": 0x9E263, "NAT_CAM_COORD": 0x9E4B1,
    "NAT_CAM_ROT": 0x9E23D, "NAT_GAME_CAM_COORD": 0x9E19B,
    "NAT_GAME_CAM_ROT": 0x9E4CB, "NAT_IS_SHOOTING": 0x19196,
    "NAT_START_RAY": 0x5EC4D, "NAT_RAY_RESULT": 0x5ECBB,
}


def joaat(data):
    h = 0
    for byte in data.lower():
        h = (h + byte) * 1025 & 0xFFFFFFFF
        h ^= h >> 6
    h = h * 9 & 0xFFFFFFFF
    return (h ^ (h >> 11)) * 32769 & 0xFFFFFFFF


def verify(directory):
    image = (directory / "menu.elf").read_bytes()[0x1000:]
    assert image[0x117818:0x117828].hex() == "e1c3fbe683beb7438510d89580ea78cd"
    header = (Path(__file__).resolve().parents[1] / "src/gta6_offsets.h").read_text()
    section = header.split("// Beta 0.11.", 1)[1].split("// Beta 0.10.", 1)[0]
    definitions = dict((key, int(value, 16)) for key, value in re.findall(
        r"#define GTA6_(\w+)\s+UINT(?:32|64)_C\((0x[0-9A-F]+)\)", section))
    assert set(SITES) == {k for k in definitions if k.startswith(("NAT_", "RVA_"))}
    operands = {site: definitions[key] + (0x400000 if key.startswith("RVA_") else 0)
                for key, site in SITES.items()}
    operands.update({0x5BA2D: 0x400000, 0x6A62D: 0x06C7C7A0, 0x3F0B2: 0x1CFE14F55D98CE23,
                     0x63B46: definitions["WRAP_CHROME"], 0x63B4B: definitions["WRAP_GOLD"],
                     0x8E52D: definitions["VEH_PAINT_CATEGORY"], 0x997EF: definitions["GRADE_NIGHT"]})
    checked = 0
    row = re.compile(r"^\s*([0-9a-f]+):\t([0-9a-f ]+)(?:\t(.*))?")
    with (directory / "menu.asm").open() as source:
        for line in source:
            match = row.match(line)
            if not match:
                continue
            address = int(match[1], 16)
            raw = bytes.fromhex(match[2])
            assert address == checked and image[address:address + len(raw)] == raw, hex(address)
            checked += len(raw)
            if address in operands:
                value = operands.pop(address)
                assert re.search(rf"\b{value:#x}\b", match[3]), hex(address)
    assert checked == 0xBCCE7 and not operands, operands

    def num(addr, fmt="I"):
        return struct.unpack_from("<" + fmt, image, addr)[0]

    def string(addr):
        return image[addr:image.index(b"\0", addr)]

    assert string(0xE03FB) == b"01.002.001 ok"
    assert num(0x102260, "Q") == 0x1CFE14F55D98CE23
    for i in range(3, 10):
        key = string(num(0xCFF50 + i * 8, "Q")).decode().upper()
        assert num(0xFC3F0 + i * 8, "Q") == definitions["MODEL_" + key], key
    assert num(0xF2400, "Q") == 0x2C2AED8CDC208C27
    assert num(0x102D34) == definitions["GRADE_NOIR"]
    assert num(0x1029F4) == definitions["GRADE_FILM"]
    assert string(num(0xC2B70, "Q")) == b"Chrome wrap"
    assert string(num(0xC2B78, "Q")) == b"Gold wrap"
    assert num(0xFA250 + (0x141368 - 0x141218) * 2) == definitions["VEH_WRAP_CATEGORY"]
    assert num(0x1159A0) == definitions["VEH_STANCE_CATEGORY"]
    prefix = string(0xD70FD) + string(0x115A70) + string(0xE0702)
    assert joaat(prefix + string(0xE17DB) + b"_08") == definitions["STANCE_LOW"]
    assert joaat(prefix + string(0xE2B21) + b"_08") == definitions["STANCE_HIGH"]
    assert (num(0xD3A7C, "f"), num(0xD39C8, "f")) == (100.0, 300.0)
    print(f"Reference 01.002.001: {checked} text bytes match, {len(SITES)} new RVAs verified")
    for key, site in SITES.items():
        print(f"{key:<24} 0x{definitions[key]:08X} at 0x{site:05X}")


if __name__ == "__main__":
    if len(sys.argv) != 2 or not __debug__:
        sys.exit("Usage: python3 tests/check_sandbox_reference.py REFERENCE_DIRECTORY")
    verify(Path(sys.argv[1]))
