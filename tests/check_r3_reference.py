"""Offline menu and optional local PS5 handler checks. No shipped reference data."""
from hashlib import sha256
from pathlib import Path
import re
import struct
import sys

from check_sandbox_reference import joaat

ROOT = Path(__file__).resolve().parents[1] / "src"
# Instruction addresses in the supplied 01.002.001 reference, relative to .text.
SITES = {
    "RVA_OBJECT_QUEUE": 0x6535B, "RVA_OBJECT_TOKEN": 0x657B5, "RVA_CREATE_OBJECT": 0x65841,
    "NAT_PLACE_OBJECT": 0x6519B, "NAT_FREEZE_ENTITY": 0x651C2,
    "NAT_REQUEST_COLLISION": 0x5EDEC, "NAT_PROBE_FLOOR": 0x5EA13,
    "RVA_HUD_TOAST_FN": 0x4387, "RVA_HUD_TOAST_MGR": 0x63691, "RVA_HUD_TOAST_READY": 0x636AE,
    "RVA_HUD_TICKER": 0x42F8, "RVA_HUD_UPDATE": 0x43F5,
    "RVA_PLAY_CUE": 0xABD0B, "RVA_CUE_MANAGER": 0xABCFB,
    "CUE_BANK": 0xABD00, "HUD_TOAST_STYLE_HELP": 0x438C, "HUD_UPDATE_STYLE": 0x43E3,
}
REUSED = {
    "RVA_ENTITY_POOLS": 0x64E50, "RVA_ENTITY_DELETE_RAW": 0x5E882,
    "RVA_GET_ENTITY_GUID": 0x5CE39, "RVA_RESOLVE_ENTITY_GUID": 0x5BAF5,
    "NAT_CLEAR_PED_TASKS": 0x5CEF6, "NAT_SET_PED_CAN_RAGDOLL": 0x9877,
    "NAT_SET_ENT_COORDS": 0x5E849, "NAT_ACTIVATE_PHYSICS": 0x40EDB,
    "NAT_SET_ENT_VELOCITY": 0x40F08, "NAT_SET_ANGULAR_VELOCITY": 0x44BC8,
    "NAT_REQUEST_MODEL": 0x650D4,
    "NAT_HAS_MODEL_LOADED": 0x65034, "NAT_RELEASE_MODEL": 0x66362,
    "NAT_IS_MODEL_CDIMAGE": 0x650B9, "NAT_IS_MODEL_VALID": 0x3A127,
    "NAT_START_RAY": 0x5EC4D, "NAT_RAY_RESULT": 0x5ECBB, "NAT_IS_PED_RAGDOLL": 0xA36D,
}
R5_SITES = {
    "RVA_DELETE_VEHICLE": 0x31E91, "RVA_WAYPOINT_MGR": 0x29318,
    "NAT_CLEAR_WANTED_FAST": 0x6913B, "NAT_CLEAR_WANTED_EVENT": 0x68FCC,
    "NAT_CLEAR_WANTED_A": 0x68FDD, "NAT_CLEAR_WANTED_B": 0x68FED,
    "NAT_INCIDENT_ACTIVE": 0x691D6, "NAT_CLEAR_INCIDENT": 0x691EB,
    "NAT_RESET_WANTED_STATE": 0x6909B, "RVA_INCIDENT_POOL_PTR": 0x6900C,
}
R6_SITES = {
    "RVA_CAM_RENDER_SLOT": 0x7D3FB, "RVA_CAM_VIEW_BUF": 0x5B127,
}
PROPS = dict(RAMP=0, BOWLING_RAMP=1, CONE=16, BALL=13, DUMPSTER=19,
             SOFA=31, TOILET=18, HAY=21, FLAMINGO=7)
CUES = {
    "POSITIVE": (0xA1E69, 0xA3373, 0xD8D0D, b"notification_positive"),
    "NEUTRAL": (0xA1F41, 0xA340F, 0xE796A, b"notification_neutral"),
    "NEGATIVE": (0xA1D49, 0xA3487, 0xE6CB4, b"notification_negative"),
    "OBJECTIVE": (0xA1E09, 0xA32D7, 0xE350E, b"objective_completed"),
}


def strings(source, name):
    body = source.split(name + "[", 1)[1].split("{", 1)[1].split("}", 1)[0]
    return re.findall(r'"([^"]+)"', body)


def verify_ragdoll(directory, values):
    # The reference menu uses only the query. The task comes from the game's
    # own PED handler. Keep the two local 01.002.001 windows optional.
    start = values["NAT_SET_PED_TO_RAGDOLL"]
    assert start == 0x06C51B20 and values["NM_RELAX"] == joaat(b"relax")
    task = directory / "set_ped_to_ragdoll.bin"
    query = directory / "is_ped_ragdoll.bin"
    if not task.exists() and not query.exists():
        print("R16: task RVA and RELAX hash checked, local handler windows absent")
        return
    setter, getter = task.read_bytes(), query.read_bytes()
    assert sha256(setter).hexdigest() == "b89bcc6d55e57cbf22c9c6ba12873dc5347cc3558bc8eeb6bb4f5f8364404ed7"
    assert sha256(getter).hexdigest() == "2663fd57691f3ac15b6259dec5883b7fb20e2a4acaae84bc28972c5d6a65f5f3"
    assert struct.unpack_from("<Q", setter, 0xD62)[0] == 0x54B629567F80CD9A
    assert struct.unpack_from("<Q", getter, 0xBA)[0] == 0xA7E3A4AAB81B1688
    assert struct.unpack_from("<I", setter, 0x125)[0] == values["NM_RELAX"]
    assert start + 0x142 + struct.unpack_from("<i", setter, 0x13E)[0] == 0x027C2190
    print("R16: both PS5 PED handlers, native IDs, RELAX mode and task factory verified")


def verify(directory):
    elf = (directory / "menu.elf").read_bytes()
    assert sha256(elf).hexdigest() == "3c08933dc6c2945386f8c0bc01f639c0fb9bea43d670e6ebad1486fc06fb1e76"
    image = elf[0x1000:]
    assert image[0xE03FB:].startswith(b"01.002.001 ok\0")
    header = (ROOT / "gta6_offsets.h").read_text()
    assert re.search(r'#define GTA6_TITLE_ID\s+"PPSA38500"', header)
    assert re.search(r'#define GTA6_VERSION_STR\s+"01\.002\.001"', header)
    section = header.split("// Beta 0.12.", 1)[1].split("// Beta 0.11.", 1)[0]
    values = {k: int(v, 0) for k, v in re.findall(
        r"^#define GTA6_(\w+)\s+(?:UINT(?:32|64)_C\()?(0x[0-9a-fA-F]+|[0-9]+)", header, re.M)}
    verify_ragdoll(directory, values)
    checked = 0
    asm = {}
    row = re.compile(r"^\s*([a-f0-9]+):\t([0-9a-f ]+)(?:\t(.*))?")
    with (directory / "menu.asm").open() as source:
        for line in source:
            m = row.match(line)
            if not m:
                continue
            addr = int(m[1], 16)
            raw = bytes.fromhex(m[2])
            assert checked == addr and image[addr:addr + len(raw)] == raw, hex(addr)
            checked += len(raw)
            if m[3]:
                asm[addr] = " ".join(m[3].split())
    assert checked == 0xBCCE7
    # objdump wraps long instruction bytes onto following lines.
    starts = list(asm)
    ends = dict(zip(starts, starts[1:] + [checked]))

    def operand(site, value):
        assert re.search(rf"\b{value:#x}\b", asm[site]), (hex(site), hex(value), asm[site])
        assert struct.pack("<I", value) in image[site:ends[site]], hex(site)

    def string(addr):
        return image[addr:image.index(b"\0", addr)]

    def num(addr, fmt):
        return struct.unpack_from("<" + fmt, image, addr)[0]

    # Direct calls/loads use virtual addresses. Only 5b9cf adds the image base.
    operand(0x5BA2D, 0x400000)
    for name, site in {**SITES, **REUSED}.items():
        operand(site, values[name] + (0x400000 if name.startswith("RVA_") else 0))
        print(f"{name:24} 0x{values[name]:08X} at 0x{site:05X}")
    for name, site in R5_SITES.items():
        operand(site, values[name] + (0x400000 if name.startswith("RVA_") else 0))
        print(f"R5 {name:21} 0x{values[name]:08X} at 0x{site:05X}")
    for name, site in R6_SITES.items():
        operand(site, values[name] + 0x400000)
        print(f"R6 {name:21} 0x{values[name]:08X} at 0x{site:05X}")
    operand(0x5B418, values["RVA_CAM_RENDER_SLOT"] + 0x400000)
    operand(0x5B12C, values["RVA_CAM_VIEW_BUF"] + 0x400000 + 0xC0)
    operand(0x5B138, values["RVA_CAM_VIEW_BUF"] + 0x400000 + 0xE0)
    for addr, label in {
        0xE8EC7: b",1379793,", 0xE223A: b"root", 0xD8473: b"lnMpTag",
        0xDA999: b"getChildAt", 0xD98CB: b"numChildren", 0xE35F8: b"width",
        0xE35FE: b"height", 0xE8E57: b"addChild",
    }.items():
        assert string(addr) == label
    assert string(0xDFB0E).startswith(b"overlay made: text %d minimap")
    assert [num(a, "d") for a in (0xD47B0, 0xD4DA0, 0xD49E8, 0xD4D68)] == [300, 1600, 150, 1000]
    assert num(0xD4AC8, "d") == 3840 and num(0xD4840, "d") == 2160
    assert num(0xD37C4, "I") == 0xBE4CCCCD and num(0xD3A38, "I") == 0x38D1B717
    assert num(0xD3F80, "Q") == 12 and num(0xD3F90, "I") == 0x3CA3D70A
    assert num(0xD39D4, "I") == 10
    assert num(0xFA250 + (0x141368 - 0x141218) * 2, "I") == values["VEH_WRAP_CATEGORY"]
    for site, name in ((0x63B46, "WRAP_CHROME"), (0x63B4B, "WRAP_GOLD"),
                       (0x63BB1, "NAT_REMOVE_VEH_ITEM"), (0x63BD2, "NAT_SET_VEH_PAINT"),
                       (0x68A68, "NAT_EXPLOSION_FX"), (0x458FE, "NAT_EXPLOSION_FX")):
        operand(site, values[name])
    # Check the factory's call, completion handle, heading basis, ground/freeze
    # arguments, object-only cleanup and the HUD/tone calling conventions.
    for site, fragment in {
        0x5B116: "xor esi,0x1", 0x5B120: "0x730", 0x5B131: "0x730",
        0x5B185: "+0xf0]", 0x5B23C: "vsqrtss", 0x5B245: "vdivss",
        0x5B27B: "[rax+0x80]", 0x5B288: "[rax+0x94]", 0x5B3A2: "# d37c4",
        0x5B3AA: "ja 5b417", 0x5B3E6: "vsubss", 0x5B40C: "vaddss",
        0x7D527: "vxorps xmm0,xmm0,xmm0", 0x7D52D: "call 5b113",
        0x465A0: "[r14+0x100]", 0x46695: "call 4c21c", 0x466D4: "# e8ec7",
        0x46713: "jmp 5822a", 0x478BC: "[r14+0x100]", 0x478F5: "# e40a9",
        0x4C234: "[rdi+0xc0]", 0x4C244: "[r14+0x18]", 0x4C3DA: "# e223a",
        0x509A7: "[r12+0x818]", 0x50A2C: "push 0x3", 0x50A3D: "call b7bdc",
        0x50A52: "push 0x3", 0x50A5E: "call b7bdc", 0x50A67: "# d98cb",
        0x50E56: "push 0x1", 0x50E6A: "call b7bdc", 0x50E96: "# e35f8",
        0x50EC4: "# e35fe", 0x50ABD: "# dfb0e", 0xB7C25: "# da999",
        0x52B59: "# d8473", 0x52B73: "+0x818]", 0x52B7A: "# e8e57",
        0x538AD: "# d4ac8", 0x538BB: "# d4840", 0x458B7: "call 68a26",
        0x458C6: "# d3f80", 0x68A3A: "# d39d4", 0x63B9F: "call 6403a",
        0x6403A: "[rdi+0x308]", 0x64041: "[rdi+0x304]", 0x64076: "[r8+0xc]",
        0x7F1A: "# fb260", 0x7F21: "# fafe0", 0x7F32: "shl rcx,0x4", 0x7F45: "call 649b1",
        0x64E25: "[r12+0x60]", 0x64E3A: "[r12+0x58]", 0x64EC3: "cmp r9d,esi",
        0x65360: "call 5b09c", 0x6537B: "[rbx+0x18]", 0x6537E: "[rbx+0x1c]",
        0x65792: "xmm0,xmm0,xmm0,0x24", 0x657A7: "0x2", 0x657D6: "0x5",
        0x657E0: "0x3f800000", 0x657ED: "call rax", 0x65846: "0x821",
        0x6584F: "0x1", 0x65858: "[rbp-0x80]", 0x6585D: "[rsp+0x60]",
        0x65863: "[rsp+0x40]", 0x65869: "[rsp+0x20]",
        0x656EA: "call 5c6b0", 0x65769: "# 14cc90", 0x65773: "# 14cc94",
        0x65783: "# 14cca0", 0x6579F: "# 14ccc0", 0x657C4: "# 14cce0",
        0x65805: "# 14cd40", 0x6580C: "mov r8,r14", 0x65830: "[r12+0x5c]",
        0x6586F: "[rsp]", 0x65877: "call rax", 0x65883: "[r12+0x5c]",
        0x65144: "push 0x4", 0x65147: "call 64b40", 0x64BA3: "call 5e85c",
        0x651A4: "push 0x4", 0x651AC: "call 64a6c", 0x651B1: "# 14ad70",
        0x651CB: "push 0x3", 0x651CE: "push 0x1", 0x651D4: "call 64a6c",
        0x2167: "# f8e10", 0x217F: "shl rax,0x5", 0x21C1: "call 5cd5a",
        0xAB8FC: "add eax,0x2", 0xAB8FF: "# 13d630", 0x1FF5: "# 13d630",
        0x5CDFA: "jmp 5ed17", 0x23E4: "call 5e9d9", 0x23E9: "cmp eax,0x2",
        0x240B: "# d3650", 0x242E: "call 5e809", 0x8826: "call 5e809",
        0x5EA00: "[rsi+0x10],0x1", 0x5EA0C: "[rsi+0x18],rdi", 0x5EA10: "push 0x4",
        0x5EDC5: "[rsi+0x10]", 0x5EDE9: "push 0x4", 0x5E846: "push 0x8",
        0x4378: "[rsi+0x50]", 0x437C: "push 0x4", 0x437F: "# d3654",
        0x43DF: "[rsi+0x50]", 0x43EA: "push 0x3", 0x43ED: "# d3700",
        0x42EC: "# dc866", 0x4303: "call rcx", 0x43CB: "# d5df5",
        0x43FC: "call 6367f", 0x636CE: "[rbx+0x44]", 0x636DF: "jmp rax",
        0xABCF4: "# 104d90", 0xABD08: "[rcx+rax*4]", 0x5C6A7: "0x2312970",
    }.items():
        assert fragment in asm[site], (hex(site), fragment, asm[site])
    assert num(0xCA040, "Q") == 0x14AD70 and string(num(0xCA038, "Q")) == b"Freeze spawned objects"
    assert values["HANDLE_TYPE_OBJECT"] == 4
    for key, site, address in [
        ("DROP_METERS", 0x8818, 0xD3984), ("PROP_FORWARD_METERS", 0x7A2C, 0xD3824),
        ("PROP_Z_OFFSET_BITS", 0x7A58, 0xD39E4), ("KEEP_HEADING_BITS", 0x8804, 0xD3A14),
        ("CUE_VOLUME_BITS", 0xABCEC, 0xD38D0),
    ]:
        assert f"# {address:x}" in asm[site]
        assert values[key] == num(address, "I" if key.endswith("_BITS") else "f")
    assert string(num(0xC9878, "Q")) == b"Teleport to space (4 km)"
    assert num(0xD3650, "f") == 1 and num(0xD37BC, "f") == 2
    assert num(0xD4594, "f") == 1
    assert num(0xD3654, "f") == 10 and num(0xD3700, "f") == 6
    labels = strings((ROOT / "prop_builds.c").read_text(), "prop_labels")
    assert len(labels) == len(PROPS)
    for label, (key, index) in zip(labels, PROPS.items()):
        record = 0xFB260 + index * 16
        model = num(record, "Q")
        assert string(0xFAFE0 + num(record+8, "H")) == label.encode()
        assert values["PROP_" + key] == model
        print(f"{label:24} 0x{model:016X} at 0x{record:05X}")
    for key, (compare, branch, name, label) in CUES.items():
        cue = values["CUE_" + key]
        operand(compare, cue)
        assert f"je {branch:x}" in asm[compare+6] and f"# {name:x}" in asm[branch]
        assert string(name) == label and joaat(label) == cue
        assert cue in struct.unpack_from("<68I", image, 0x104D90)
        print(f"{label.decode():24} 0x{cue:08X} at 0x{compare:05X}")
    source = (ROOT / "teleports.c").read_text()
    labels = strings(source, "place_labels")
    coords = re.findall(r"\{\{(-?[\d.]+)f, (-?[\d.]+)f, (-?[\d.]+)f\}\}", source)
    assert len(coords) == 8 and len(labels) == len(coords) + 1
    for i, xyz in enumerate(coords):
        row = 0xCF080 + 64*i
        assert num(row, "Q") == i << 32 | 0x440000
        assert string(num(row+8, "Q")) == labels[i].encode()
        addr = 0xF8E10 + 32*i
        assert image[addr:addr+12] == struct.pack("<3f", *map(float, xyz))
        print(f"{labels[i]:24} {', '.join(xyz)} at 0x{addr:05X}")
    audited = set(SITES) | {"PROP_" + key for key in PROPS} | {"CUE_" + key for key in CUES}
    audited.update(("HANDLE_TYPE_OBJECT", "DROP_METERS", "PROP_FORWARD_METERS", "PROP_Z_OFFSET_BITS",
                    "KEEP_HEADING_BITS", "CUE_VOLUME_BITS"))
    assert audited == set(re.findall(r"^#define GTA6_(\w+)", section, re.M))
    print("Beta 0.15: 2 camera RVAs, HUD minimap path and stage, ragdoll impulses and wrap category verified")
    print(f"Beta 0.12: {checked} text bytes match, 14 RVAs, {len(REUSED)} reused sites, "
          "9 props, 8 landmarks, 4000 m drop, 3 HUD paths and 4 cues verified")


if __name__ == "__main__":
    if len(sys.argv) != 2 or not __debug__:
        sys.exit("Usage: python3 tests/check_r3_reference.py REFERENCE_DIRECTORY")
    verify(Path(sys.argv[1]))
