# SPDX-License-Identifier: GPL-2.0-or-later
"""Match SDM encoding rows against the source-bound bundle decoder.

The selectors and operand expressions below come from the cited manual
tables. View predicates split decoder tags shared by several SDM forms.
They inspect the returned record, including its original raw slot when
the decoder retains a completer there.
"""

from dataclasses import dataclass
from itertools import product
from pathlib import Path


@dataclass(frozen=True)
class Row:
    # The observation is packed in observation_fields order. Operands
    # omitted by a format may still occupy ignored ABI fields.
    opcode: str
    unit: str
    fields: tuple
    r2: str = "0"
    r3: str = "0"
    imm: str = "0"
    tail: int | str = 2
    condition: str = ""
    keep: str = "fun _ => true"
    qualifier: str = r"((raw.extractLsb' 0 6).zeroExtend 8)"
    destination: str = r"((raw.extractLsb' 6 7).zeroExtend 8)"
    metadata: str = "0#48"
    feature_bit: int | None = None
    supplemental: bool = False
    direct: bool = False


def bits(low, width):
    return f"raw.extractLsb' {low} {width}"


def r(low, width=7):
    return f"({bits(low, width)}).zeroExtend 8"


def cat(*fields):
    return "(" + " ++ ".join(bits(*field) for field in fields) + ")"


def imm(*fields):
    return f"{cat(*fields)}.signExtend 64"


def alu_rows():
    # SDM 3:301–303, Table 4-74. A1/A2 leave bit 36 ignored.
    for name, idx, opcode, x4, x2b in (
        ("add", 1, "ADD", 0, 0), ("add", 2, "ADD_ONE", 0, 1),
        ("sub", 1, "SUB", 1, 1), ("sub", 2, "SUB_ONE", 1, 0),
        ("addp4", 1, "ADDP4", 2, 0), ("and", 1, "AND", 3, 0),
        ("andcm", 1, "ANDCM", 3, 1), ("or", 1, "OR", 3, 2), ("xor", 1, "XOR", 3, 3),
    ):
        yield (name, name, "A1", idx), Row(
            opcode, "a", ((37, 4, 8), (33, 3, 0), (29, 4, x4), (27, 2, x2b)), r(13), r(20))
    for name, opcode, x4 in (("shladd", "SHLADD", 4), ("shladdp4", "SHLADDP4", 6)):
        yield (name, name, "A2", 1), Row(
            opcode, "a", ((37, 4, 8), (33, 3, 0), (29, 4, x4)), r(13), r(20),
            f"({bits(27, 2)}).zeroExtend 64 + 1")
    for name, x4, x2b in (("sub", 9, 1), ("and", 11, 0), ("andcm", 11, 1),
                           ("or", 11, 2), ("xor", 11, 3)):
        yield (name, name, "A3", 3 if name == "sub" else 2), Row(
            name.upper() + "_IMM", "a", ((37, 4, 8), (33, 3, 0), (29, 4, x4), (27, 2, x2b)),
            r3=r(20), imm=imm((36, 1), (13, 7)))
    a4 = Row("ADDS", "a", ((37, 4, 8), (33, 3, 4)),
             r3=r(20), imm=imm((36, 1), (27, 6), (13, 7)))
    a5 = Row("ADDL", "a", ((37, 4, 9),),
             r3=r(20, 2), imm=imm((36, 1), (22, 5), (27, 9), (13, 7)))
    yield ("add", "adds", "A4", 4), a4
    yield ("add", "addl", "A5", 5), a5
    yield ("add", "add", "pseudo-op", 3), a4
    yield ("add", "add", "pseudo-op", 3), a5
    yield ("addp4", "addp4", "A4", 2), Row(
        "ADDP4_IMM", "a", ((37, 4, 8), (33, 3, 6)), r3=a4.r3, imm=a4.imm)
    # 3:178–179 specify the exact physical MOV encodings.
    yield ("mov-gr", "mov", "pseudo-op", 1), Row(
        a4.opcode, a4.unit, a4.fields + ((36, 1, 0), (27, 6, 0), (13, 7, 0)), r3=a4.r3,
        keep="fun decoded => decoded.extractLsb' 82 64 == 0")
    yield ("mov-imm", "mov", "pseudo-op", 1), Row(
        a5.opcode, a5.unit, a5.fields + ((20, 2, 0),), imm=a5.imm,
        keep="fun decoded => decoded.extractLsb' 194 8 == 0")


def multimedia_rows():
    # Tables 4-13–4-15 assign za:zb, x4 and x2b. The shared C tag carries
    # saturation/rounding in its decoded immediate; use it to split the forms.
    for family, x4 in (("padd", 0), ("psub", 1)):
        for (size, width), (index, suffix, ext) in product(
                enumerate((1, 2, 4)), ((1, "", 0), (2, ".sss", 1), (3, ".uus", 3), (4, ".uuu", 2))):
            if width == 4 and ext:
                continue
            mnemonic = f"{family}{width}{suffix}"
            yield (family, mnemonic, "A9", size * 4 + index), Row(
                f"{family.upper()}{width}", "a",
                ((37, 4, 8), (36, 1, size >> 1), (34, 2, 1), (33, 1, size & 1),
                 (29, 4, x4), (27, 2, ext)), r(13), r(20), str(ext),
                keep=f"fun decoded => decoded.extractLsb' 82 64 == {ext}")
    for size, width in enumerate((1, 2)):
        for ext, suffix in ((2, ""), (3, ".raz")):
            yield ("pavg", f"pavg{width}{suffix}", "A9", size * 2 + ext - 1), Row(
                f"PAVG{width}", "a", ((37, 4, 8), (36, 1, 0), (34, 2, 1), (33, 1, size),
                                      (29, 4, 2), (27, 2, ext)), r(13), r(20), str(ext - 2),
                keep=f"fun decoded => decoded.extractLsb' 82 64 == {ext - 2}")
        yield ("pavgsub", f"pavgsub{width}", "A9", size + 1), Row(
            f"PAVGSUB{width}", "a", ((37, 4, 8), (36, 1, 0), (34, 2, 1), (33, 1, size),
                                     (29, 4, 3), (27, 2, 2)), r(13), r(20))
    for size, width in enumerate((1, 2, 4)):
        for ext, rel in ((0, "EQ"), (1, "GT")):
            yield ("pcmp", f"pcmp{width}.prel", "A9", size + 1), Row(
                f"PCMP{width}_{rel}", "a", ((37, 4, 8), (36, 1, size >> 1), (34, 2, 1),
                                           (33, 1, size & 1), (29, 4, 9), (27, 2, ext)), r(13), r(20))
    for name, ext in (("pshladd", 4), ("pshradd", 6)):
        yield (name, f"{name}2", "A10", 1), Row(
            f"{name.upper()}2", "a", ((37, 4, 8), (36, 1, 0), (34, 2, 1), (33, 1, 1),
                                      (29, 4, ext)), r(13), r(20),
            f"({bits(27, 2)}).zeroExtend 64 + 1", condition=f"{bits(27, 2)} ≤ 2")


def major_seven(size, a, b, c=None):
    fields = ((37, 4, 7), (36, 1, size >> 1), (34, 2, a), (33, 1, size & 1),
              (32, 1, 0), (28, 2, b))
    return fields + (((30, 2, c),) if c is not None else ())


def integer_rows():
    # SDM 3:312–315 and 3:368–369. I2's bit 27 and I3's bits 27:24 are white.
    for family, width, suffix, index, size, a, b, c in (
        ("pmpy", 2, ".r", 1, 1, 2, 1, 3), ("pmpy", 2, ".l", 2, 1, 2, 3, 3),
        ("pack", 2, ".sss", 1, 1, 2, 2, 0), ("pack", 2, ".uss", 2, 1, 2, 0, 0),
        ("pack", 4, ".sss", 3, 2, 2, 2, 0), ("pmin", 1, ".u", 1, 0, 2, 1, 0),
        ("pmin", 2, "", 2, 1, 2, 3, 0), ("pmax", 1, ".u", 1, 0, 2, 1, 1),
        ("pmax", 2, "", 2, 1, 2, 3, 1), ("psad", 1, "", 1, 0, 2, 3, 2),
    ):
        name = f"{family}{width}{suffix}"
        yield (family, name, "I2", index), Row(
            name.upper().replace(".", "_"), "i", major_seven(size, a, b, c), r(13), r(20))
    for opcode, b in (("MPY4", 1), ("MPYSHL4", 3)):
        mnemonic = opcode.lower()
        yield (mnemonic, mnemonic, "I2", 1), Row(
            opcode, "i", major_seven(2, 0, b, 3), r(13), r(20), feature_bit=33)
    for size, width in enumerate((1, 2, 4)):
        for family, c, suffix, b, idx in (
                ("mix", 2, "l", 2, 1), ("mix", 2, "r", 0, 4),
                ("unpack", 1, "h", 0, 1), ("unpack", 1, "l", 2, 4)):
            name = f"{family}{width}.{suffix}"
            yield (family, name, "I2", idx + size), Row(
                name.upper().replace(".", "_"), "i", major_seven(size, 2, b, c), r(13), r(20))
    for idx, ext, suffix, opcode in ((1, 3, "", "PMPYSH2"), (2, 1, ".u", "PMPYSH2_U")):
        count = bits(30, 2)
        yield ("pmpyshr", f"pmpyshr2{suffix}", "I1", idx), Row(
            opcode, "i", major_seven(1, 0, ext), r(13), r(20),
            f"if {count} = 0 then 0 else if {count} = 1 then 7 else if {count} = 2 then 15 else 16")
    mux_type = bits(20, 4)
    yield ("mux", "mux1", "I3", 1), Row(
        "MUX1", "i", major_seven(0, 3, 2, 2), r(13), imm=f"({mux_type}).zeroExtend 64",
        condition=f"({mux_type} = 0 ∨ (8 ≤ {mux_type} ∧ {mux_type} ≤ 11))")
    yield ("mux", "mux2", "I4", 2), Row(
        "MUX2", "i", major_seven(1, 3, 2, 2), r(13), imm=f"({bits(20, 8)}).zeroExtend 64")
    yield ("popcnt", "popcnt", "I9", 1), Row(
        "POPCNT", "i", major_seven(1, 1, 1, 2) + ((13, 7, 0),), r3=r(20))
    yield ("clz", "clz", "I9", 1), Row(
        "CLZ", "i", major_seven(1, 1, 1, 3) + ((13, 7, 0),), r3=r(20), feature_bit=32)
    for size, width in ((1, 2), (2, 4), (3, None)):
        for left, unsigned in ((True, False), (False, False), (False, True)):
            family = ("p" if width else "") + ("shl" if left else "shr")
            mnemonic = family + (str(width) if width else "") + (".u" if unsigned else "")
            opcode = mnemonic.upper().replace(".", "_" if width else "")
            index = ((size - 1) * (2 if left else 4) if width else 0) + (2 if unsigned else 0) + 1
            if not width and unsigned:
                index = 2
            keep_reg = "fun decoded => decoded.extractLsb' 82 64 == -1" if width else "fun _ => true"
            yield (family, mnemonic, "I7" if left else "I5", index), Row(
                opcode, "i", major_seven(size, 0, 0 if unsigned or left else 2, int(left)),
                r(20) if left and not width else r(13), r(13) if left and not width else r(20),
                "-1" if width else "0", keep=keep_reg)
            if width:
                yield (family, mnemonic, "I8" if left else "I6", index + 1), Row(
                    opcode, "i", major_seven(size, 3 if left else 1, 1 if unsigned or left else 3, int(left)),
                    r(13) if left else "0", "0" if left else r(20),
                    f"31 - ({bits(20, 5)}).zeroExtend 64" if left else f"({bits(14, 5)}).zeroExtend 64",
                    keep="fun decoded => decoded.extractLsb' 82 64 != -1")
    for opcode, extension in (("SXT", 0x14), ("ZXT", 0x10)):
        for offset, width in enumerate((1, 2, 4)):
            yield (opcode.lower(), opcode.lower() + "xsz", "I29", 1), Row(
                f"{opcode}{width}", "i", ((37, 4, 0), (33, 3, 0), (27, 6, extension + offset)), r3=r(20))


def bitfield_rows():
    # SDM 3:315–316 and Table 4-74. The ABI retains unextended source imm8.
    length = f"(({bits(27, 6)}).zeroExtend 7 + 1)"
    def packed(pos, size=length, source="0#8"):
        return f"({source} ++ {size} ++ {pos}).zeroExtend 64"
    yield ("shrp", "shrp", "I10", 1), Row(
        "SHRP_IMM", "i", ((37, 4, 5), (33, 3, 6)), r(13), r(20), f"({bits(27, 6)}).zeroExtend 64")
    covers_to_end = ("fun decoded => decoded.extractLsb' 88 7 + "
                   "(decoded.extractLsb' 82 6).zeroExtend 7 == 64")
    for signed, opcode, mnemonic, idx in ((1, "EXTR", "extr", 1), (0, "EXTRU", "extr.u", 2)):
        yield ("extr", mnemonic, "I11", idx), Row(
            opcode, "i", ((37, 4, 5), (33, 3, 2), (13, 1, signed)), r3=r(20),
            imm=packed(f"({bits(14, 6)})"))
        # 3:247 selects exactly the extract encodings with pos + len = 64.
        yield ("shr", "shr" if signed else "shr.u", "pseudo-op", 3 if signed else 4), Row(
            opcode, "i", ((37, 4, 5), (33, 3, 2), (13, 1, signed)), r3=r(20),
            imm=packed(f"({bits(14, 6)})"),
            condition=f"{bits(27, 6)} = 63 - {bits(14, 6)}", keep=covers_to_end)
    pos = f"(63 - {bits(20, 6)})"
    yield ("dep", "dep.z", "I12", 3), Row(
        "DEPZ", "i", ((37, 4, 5), (33, 3, 3), (26, 1, 0)), r(13), imm=packed(pos))
    # 3:244 selects the I12 encodings with pos + len = 64.
    yield ("shl", "shl", "pseudo-op", 2), Row(
        "DEPZ", "i", ((37, 4, 5), (33, 3, 3), (26, 1, 0)), r(13), imm=packed(pos),
        condition=f"{bits(27, 6)} = {bits(20, 6)}", keep=covers_to_end)
    yield ("dep", "dep.z", "I13", 4), Row(
        "DEPZ_IMM", "i", ((37, 4, 5), (33, 3, 3), (26, 1, 1)),
        imm=packed(pos, source=cat((36, 1), (13, 7))))
    yield ("dep", "dep", "I15", 1), Row(
        "DEP", "i", ((37, 4, 4),), r(13), r(20),
        packed(f"(63 - {bits(31, 6)})", f"(({bits(27, 4)}).zeroExtend 7 + 1)"))


def compare_rows():
    # Tables 4-10 and 4-11. The two predicate targets are encoded in the
    # same positions in A6, A7, and A8. The A7 r2 field is literal zero.
    for width, prefix in enumerate(("CMP", "CMP4")):
        family = prefix.lower()
        for (fmt, idx), (major, relation, update) in product(
                (("A6", 1), ("A7", 3), ("A8", 2)),
                ((12, "LT", "AND"), (13, "LTU", "OR"), (14, "EQ", "OR_ANDCM"))):
            fmt_fields = ((36, 1, int(fmt == "A7")),) if fmt != "A8" else ()
            if fmt == "A7":
                fmt_fields += ((13, 7, 0),)
            base = ((37, 4, major), (34, 2, width + 2 * (fmt == "A8"))) + fmt_fields
            names = ((0, None, relation), (1, 0, f"EQ_{update}"), (1, 1, f"NE_{update}"))
            if fmt == "A7":
                names = tuple((ta, c, f"{name}_{update}") for (ta, c), name in zip(
                    product(range(2), repeat=2), ("GT", "LE", "GE", "LT"), strict=True))
            for ta, c, name in names:
                opcode = f"{prefix}_{name}" + ("_IMM" if fmt == "A8" else "")
                fields = base + ((33, 1, ta),) + (((12, 1, c),) if c is not None else ())
                yield (family, f"{family}.crel.ctype", fmt, idx), Row(
                    opcode, "a", fields, r(13) if fmt == "A6" else "0", r(20),
                    imm((36, 1), (13, 7)) if fmt == "A8" else "0",
                    tail=f"2#82 + (({bits(12, 1)}).zeroExtend 82 <<< 12)" if c is None else 2,
                    destination="0", metadata=f"{r(6, 6)} ++ {r(27, 6)} ++ 0#32")


def system_rows():
    # SDM 3:342–344 and 3:347–349. The B8 qualifier is constant zero.
    for family, name, idx, opcode, ext in (
        ("bsw", "bsw.0", 1, "BSW0", 0x0C), ("bsw", "bsw.1", 2, "BSW1", 0x0D),
        ("clrrrb", "clrrrb", 1, "CLRRRB", 0x04), ("clrrrb", "clrrrb.pr", 2, "CLRRRB_PR", 0x05),
        ("cover", "cover", 1, "COVER", 0x02), ("epc", "epc", 1, "EPC", 0x10),
        ("rfi", "rfi", 1, "RFI", 0x08), ("vmsw", "vmsw.0", 1, "VMSW", 0x18),
        ("vmsw", "vmsw.1", 2, "VMSW", 0x19),
    ):
        virtual = opcode == "VMSW"
        yield (family, name, "B8", idx), Row(
            opcode, "b", ((37, 4, 0), (27, 6, ext), (0, 6, 0)), destination="0",
            imm=str(ext & 1) if virtual else "0",
            keep=f"fun decoded => decoded.extractLsb' 82 64 == {ext & 1}" if virtual else "fun _ => true")
    for family, name, idx, opcode, x6 in (
        ("invala", "invala", 1, "INVALA", 0x10), ("fwb", "fwb", 1, "FWB", 0x20),
        ("mf", "mf", 1, "MF", 0x22), ("mf", "mf.a", 2, "MF_A", 0x23),
        ("srlz", "srlz.d", 2, "SRLZ_D", 0x30), ("srlz", "srlz.i", 1, "SRLZ", 0x31),
        ("sync", "sync.i", 1, "SYNC_I", 0x33), ("loadrs", "loadrs", 1, "LOADRS", 0x0A),
        ("flushrs", "flushrs", 1, "FLUSHRS", 0x0C),
    ):
        rse = family in ("loadrs", "flushrs")
        yield (family, name, "M25" if rse else "M24", idx), Row(
            opcode, "m", ((37, 4, 0), (33, 3, 0), (27, 6, x6)) + (((0, 6, 0),) if rse else ()),
            destination="0")
    for idx, instruction, opcode in ((1, "fc", "FC"), (2, "fc.i", "FC_I")):
        yield ("fc", instruction, "M28", idx), Row(
            opcode, "m", ((37, 4, 1), (36, 1, idx - 1), (33, 3, 0), (27, 6, 0x30)),
            r3=r(20), destination="0")
    for family, opcode, fmt, idx, ext, dest, operand, constant in (
        ("mov-cr", "MOV_GRCR", "M32", 2, 0x2C, r(13), r(20), "0"),
        ("mov-cr", "MOV_CRGR", "M33", 1, 0x24, r(6), r(20), "0"),
        ("mov-psr", "MOV_GRPSR", "M35", 2, 0x2D, r(13), "0", "1"),
        ("mov-psr", "MOV_PSRGR", "M36", 1, 0x25, r(6), "0", "0"),
        ("mov-um", "MOV_GRUM", "M35", 2, 0x29, r(13), "0", "0"),
        ("mov-um", "MOV_UMGR", "M36", 1, 0x21, r(6), "0", "0"),
    ):
        yield (family, "mov", fmt, idx), Row(
            opcode, "m", ((37, 4, 1), (33, 3, 0), (27, 6, ext)),
            r2=operand, imm=constant, destination=dest)
    for name, ext in (("rum", 5), ("ssm", 6), ("rsm", 7)):
        yield (name, name, "M44", 1), Row(
            name.upper(), "m", ((37, 4, 0), (33, 3, 0), (27, 4, ext)),
            imm=f"{cat((36, 1), (31, 2), (6, 21))}.zeroExtend 64", destination="0")
    for family, name, fmt, idx, ext, r2, r3, dst, release in (
        ("itc", "itc.d", "M41", 2, 0x2E, r(13), r(20), "0", False),
        ("itc", "itc.i", "M41", 1, 0x2F, r(13), r(20), "0", False),
        ("itr", "itr.d", "M42", 2, 0x0E, r(13), r(20), "0", False),
        ("itr", "itr.i", "M42", 1, 0x0F, r(13), r(20), "0", False),
        ("ptc.l", "ptc.l", "M45", 1, 0x09, r(13), r(20), "0", True),
        ("ptc.g-ptc.ga", "ptc.g", "M45", 1, 0x0A, r(13), r(20), "0", True),
        ("ptc.g-ptc.ga", "ptc.ga", "M45", 2, 0x0B, r(13), r(20), "0", True),
        ("ptr", "ptr.d", "M45", 1, 0x0C, r(13), r(20), "0", False),
        ("ptr", "ptr.i", "M45", 2, 0x0D, r(13), r(20), "0", False),
        ("thash", "thash", "M46", 1, 0x1A, "0", r(20), r(6), False),
        ("ttag", "ttag", "M46", 1, 0x1B, "0", r(20), r(6), False),
        ("tpa", "tpa", "M46", 1, 0x1E, "0", r(20), r(6), False),
        ("tak", "tak", "M46", 1, 0x1F, "0", r(20), r(6), False),
        ("ptc.e", "ptc.e", "M47", 1, 0x34, r(13), r(20), "0", True),
    ):
        yield (family, name, fmt, idx), Row(
            name.upper().replace(".", "_"), "m", ((37, 4, 1), (33, 3, 0), (27, 6, ext)),
            r2, r3, destination=dst, tail=2 + (int(release) << 13))
    # M34 pack order is sor:sol:sof; the implicit AR is ar.pfs.
    yield ("alloc", "alloc", "M34", 1), Row(
        "ALLOC", "m", ((37, 4, 1), (33, 3, 6)),
        imm=f"{cat((27, 4), (20, 7), (13, 7))}.zeroExtend 64")
    # SDM 3:320–322, Table 4-74.
    yield ("mov-pr", "mov", "I23", 2), Row(
        "MOV_GRPR", "i", ((37, 4, 0), (33, 3, 3)),
        imm=f"({cat((36, 1), (24, 8), (6, 7))} ++ 0#1).signExtend 64", destination=r(13))
    yield ("mov-pr", "mov", "I24", 3), Row(
        "MOV_PR_ROT_IMM", "i", ((37, 4, 0), (33, 3, 2)),
        imm=f"({cat((36, 1), (6, 27))} ++ 0#16).signExtend 64", destination="0")
    yield ("mov-pr", "mov", "I25", 1), Row(
        "MOV_PRGR", "i", ((37, 4, 0), (33, 3, 0), (27, 6, 0x33)), r2=r(13, 3))
    yield ("mov-ip", "mov", "I25", 1), Row(
        "MOV_CURRENT_IP", "i", ((37, 4, 0), (33, 3, 0), (27, 6, 0x30)))
    yield ("mov-br", "mov", "I22", 1), Row(
        "MOV_BRGR", "i", ((37, 4, 0), (33, 3, 0), (27, 6, 0x31)), r2=r(13, 3))


def floating_rows():
    # SDM 3:362–364. F9's upper three bits are white. The decoder still
    # transports raw values from those and other unused fields in its ABI.
    metadata = f"{r(27, 6)} ++ 0#24 ++ {r(34, 2)} ++ 0#8"
    for name, ext, family, index in (
        ("fand", 0x2C, "fand", 1), ("fandcm", 0x2D, "fandcm", 1),
        ("for", 0x2E, "for", 1), ("fxor", 0x2F, "fxor", 1),
        ("fpack", 0x28, "fpack", 1), ("fswap", 0x34, "fswap", 1),
        ("fswap.nl", 0x35, "fswap", 2), ("fswap.nr", 0x36, "fswap", 3),
        ("fmix.l", 0x3B, "fmix", 1), ("fmix.r", 0x3A, "fmix", 2), ("fmix.lr", 0x39, "fmix", 3),
        ("fsxt.l", 0x3D, "fsxt", 1), ("fsxt.r", 0x3C, "fsxt", 2),
        ("fmerge.se", 0x12, "fmerge", 3),
    ):
        yield (family, name, "F9", index), Row(
            name.upper().replace(".", "_"), "f", ((37, 4, 0), (33, 1, 0), (27, 6, ext)),
            r(13), r(20), metadata=metadata)
    for major, prefix in ((0, "f"), (1, "fp")):
        meta = f"{r(34, 2)} ++ 0#24 ++ {r(34, 2)} ++ 0#8" if major else metadata
        for op, ext in (("min", 0x14), ("max", 0x15), ("amin", 0x16), ("amax", 0x17)):
            family = prefix + op
            yield (family, f"{family}.sf", "F8", 1), Row(
                family.upper(), "f", ((37, 4, major), (33, 1, 0), (27, 6, ext)),
                r(13), r(20), imm=str(ext & 7) if major else "0", metadata=meta)
        for trunc, unsigned in product(range(2), repeat=2):
            family = prefix + "cvt.fx"
            mnemonic = family + ("u" if unsigned else "") + (".trunc" if trunc else "") + ".sf"
            ext = trunc * 2 + unsigned
            opcode = "FPCVT" if major else ("FCVT_FXU" if unsigned else "FCVT_FX")
            yield (family, mnemonic, "F10", 1 + trunc + 2 * unsigned), Row(
                opcode, "f", ((37, 4, major), (33, 1, 0), (27, 6, 0x18 + ext)),
                r(13), r(20), str(ext), metadata=meta,
                keep=f"fun decoded => decoded.extractLsb' 82 64 == {ext}")
    for ext in range(8):
        yield ("fpcmp", "fpcmp.frel.sf", "F8", 1), Row(
            "FPCMP", "f", ((37, 4, 1), (33, 1, 0), (27, 6, 0x30 + ext)), r(13), r(20), str(ext),
            keep=f"fun decoded => decoded.extractLsb' 82 64 == {ext}",
            metadata=f"{r(34, 2)} ++ 0#24 ++ {r(34, 2)} ++ 0#8")
    yield ("fcvt.xf", "fcvt.xf", "F11", 1), Row(
        "FCVT_XF", "f", ((37, 4, 0), (33, 1, 0), (27, 6, 0x1C)), r(13), r(20), metadata=metadata)
    for idx, ext, name in ((12, 4, "fsetc"), (13, 5, "fclrf"), (14, 8, "fchkf")):
        yield (name, name + ".sf", f"F{idx}", 1), Row(
            name.upper(), "f", ((37, 4, 0), (33, 1, 0), (27, 6, ext)), r(13), r(20),
            imm=f"({cat((36, 1), (6, 20))} ++ 0#4).signExtend 64" if idx == 14 else "0",
            metadata=f"{r(34, 2)} ++ 0#24 ++ {r(34, 2)} ++ 0#8")


def floating_misc_rows():
    # SDM 3:359–361 and Table 4-74. Status and compare completers
    # retained in raw are independent of register and class operands.
    status = r(34, 2)
    pred1, pred2 = r(6, 6), r(27, 6)
    unc = f"2#82 + (({bits(12, 1)}).zeroExtend 82 <<< 12)"
    preds_and_status = f"{pred1} ++ {pred2} ++ 0#16 ++ {status} ++ 0#8"
    yield ("fcmp", "fcmp.frel.fctype.sf", "F4", 1), Row(
        "FCMP", "f", ((37, 4, 4),), r(13), r(20),
        f"{cat((33, 1), (36, 1))}.zeroExtend 64", tail=unc, metadata=preds_and_status)
    yield ("fclass", "fclass.fcrel.fctype", "F5", 1), Row(
        "FCLASS", "f", ((37, 4, 5),), r(13),
        imm=f"{cat((20, 7), (33, 2))}.zeroExtend 64", tail=unc,
        destination="0", metadata=preds_and_status)
    for major, square in product(range(2), repeat=2):
        name = ("fp" if major else "f") + ("rsqrta" if square else "rcpa")
        pred = pred2 if not major and not square else "0#8"
        yield (name, name + ".sf", "F7" if square else "F6", 1), Row(
            name.upper(), "f", ((37, 4, major), (36, 1, square), (33, 1, 1)),
            "0" if square else r(13), r(20), tail=2050,
            metadata=f"{pred} ++ {pred2} ++ 0#16 ++ {status} ++ 0#8")
    three_sources = f"{r(27)} ++ 0#24 ++ {status} ++ 0#8"
    yield ("fselect", "fselect", "F3", 1), Row(
        "FSELECT", "f", ((37, 4, 14), (36, 1, 0)), r(13), r(20), metadata=three_sources)
    for name, idx, ext in (("xma.l", 1, 0), ("xma.h", 3, 3)):
        yield ("xma", name, "F2", idx), Row(
            name.upper().replace(".", "_"), "f", ((37, 4, 14), (36, 1, 1), (34, 2, ext)),
            r(13), r(20), metadata=three_sources)
    yield ("xma", "xma.lu", "pseudo-op", 2), Row(
        "XMA_L", "f", ((37, 4, 14), (36, 1, 1), (34, 2, 0)),
        r(13), r(20), metadata=three_sources)
    for name, idx, ext in (("xmpy.l", 1, 0), ("xmpy.lu", 2, 0), ("xmpy.h", 3, 3)):
        yield ("xmpy", name, "pseudo-op", idx), Row(
            "XMA_L" if ext == 0 else "XMA_H", "f", ((37, 4, 14), (36, 1, 1), (34, 2, ext), (13, 7, 0)),
            r3=r(20), metadata=three_sources,
            keep="fun decoded => decoded.extractLsb' 202 8 == 0")
    high_unsigned = ((37, 4, 14), (36, 1, 1), (34, 2, 2))
    yield ("xma", "xma.hu", "F2", 4), Row(
        "XMA_HU", "f", high_unsigned, r(13), r(20),
        condition=f"{bits(13, 7)} ≠ 0", metadata=three_sources)
    mul = Row("XMPY_HU", "f", high_unsigned + ((13, 7, 0),), r3=r(20), metadata=three_sources)
    yield ("xma", "xma.hu", "F2", 4), mul
    yield ("xmpy", "xmpy.hu", "pseudo-op", 4), mul
    # Table 4-64 gives the packed selectors. f2=f0 specializes the
    # multiply aliases on 3:92, 3:115 and 3:122.
    for name, ext in (("fpma", 9), ("fpms", 11), ("fpnma", 13)):
        base = ((37, 4, ext), (36, 1, 1))
        metadata = f"{r(27)} ++ 0#24 ++ {status} ++ 2#8"
        yield (name, name + ".sf", "F1", 1), Row(
            name.upper(), "f", base, r(13), r(20), metadata=metadata)
        if name != "fpms":
            alias = "fpmpy" if name == "fpma" else "fpnmpy"
            yield (alias, alias + ".sf", "pseudo-op", 1), Row(
                name.upper(), "f", base + ((13, 7, 0),), r3=r(20), metadata=metadata,
                keep="fun decoded => decoded.extractLsb' 202 8 == 0")
    # Scalar precision s/d/none is selected by the major and x fields.
    for alias in (False, True):
        precision = f"(if {bits(37, 1)} = 1 then 2#8 else {r(36, 1)})"
        yield ("fnmpy" if alias else "fnma", "fnmpy.pc.sf" if alias else "fnma.pc.sf",
               "pseudo-op" if alias else "F1", 1), Row(
            "FNMA", "f", (),
            "0" if alias else r(13), r(20), metadata=f"{r(27)} ++ 0#24 ++ {status} ++ {precision}",
            condition=f"({bits(37, 4)} = 12 ∨ ({bits(37, 4)} = 13 ∧ {bits(36, 1)} = 0))"
                      + (f" ∧ {bits(13, 7)} = 0" if alias else ""),
            keep="fun decoded => decoded.extractLsb' 202 8 == 0" if alias else "fun _ => true")


def floating_alias_rows():
    # The F9 register equality and zero specializations are specified by
    # the pseudo-op descriptions on 3:55, 3:88–89, 3:95, 3:118–119, 3:177.
    # The shared records carry both original sources, except for the
    # parallel specialized tags which carry only f3.
    equal_sources = "fun decoded => decoded.extractLsb' 202 8 == decoded.extractLsb' 194 8"
    zero_source = "fun decoded => decoded.extractLsb' 202 8 == 0"
    same = f"{bits(13, 7)} = {bits(20, 7)}"
    nonzero = f"{bits(13, 7)} ≠ 0"
    for ext, opcode, suffix in ((0x10, "FMERGE_S", "s"), (0x11, "FMERGE", "ns")):
        base = ((37, 4, 0), (33, 1, 0), (27, 6, ext))
        metadata = f"{r(27, 6)} ++ 0#24 ++ {r(34, 2)} ++ 0#8"
        yield ("fmerge", f"fmerge.{suffix}", "F9", 2 if suffix == "s" else 1), Row(
            opcode, "f", base, r(13), r(20), metadata=metadata)
        alias = "fabs" if suffix == "s" else "fnegabs"
        yield (alias, alias, "pseudo-op", 1), Row(
            opcode, "f", base + ((13, 7, 0),), r3=r(20), metadata=metadata, keep=zero_source)
        family, name = ("mov-fr", "mov") if suffix == "s" else ("fneg", "fneg")
        yield (family, name, "pseudo-op", 1), Row(
            opcode, "f", base, r(20), r(20), metadata=metadata, condition=same, keep=equal_sources)
    for ext, opcode, suffix, idx in ((0x10, "FPMERGE_S", "s", 2),
                                      (0x11, "FPMERGE", "ns", 1), (0x12, "FPMERGE_SE", "se", 3)):
        base = ((37, 4, 1), (33, 1, 0), (27, 6, ext))
        suffix_guard = f"{nonzero} ∧ ¬ ({same})" if suffix == "ns" else nonzero if suffix == "s" else ""
        key = ("fpmerge", f"fpmerge.{suffix}", "F9", idx)
        yield key, Row(opcode, "f", base, r(13), r(20), str(ext & 7), condition=suffix_guard,
                       metadata=f"{r(34, 2)} ++ 0#24 ++ {r(34, 2)} ++ 0#8")
        if suffix != "se":
            alias = "fpabs" if suffix == "s" else "fpnegabs"
            row = Row(alias.upper(), "f", base + ((13, 7, 0),), r(20),
                      metadata=f"0#32 ++ {r(34, 2)} ++ 0#8")
            yield key, row
            yield (alias, alias, "pseudo-op", 1), row
        if suffix == "ns":
            row = Row("FPNEG", "f", base, r(20), condition=f"{same} ∧ {nonzero}",
                      metadata=f"0#32 ++ {r(34, 2)} ++ 0#8")
            yield key, row
            yield ("fpneg", "fpneg", "pseudo-op", 1), row
            # fneg with f3=f0 has the same physical encoding as fpnegabs.
            yield ("fpneg", "fpneg", "pseudo-op", 1), Row(
                "FPNEGABS", "f", base + ((13, 7, 0), (20, 7, 0)),
                metadata=f"0#32 ++ {r(34, 2)} ++ 0#8", keep=zero_source)
    # Table 4-64's scalar FMA/FMS precision assignments and the
    # constant-register specializations specified on 3:56, 3:73, 3:85,
    # 3:93 and 3:136. Select the FMA versus FMS origin of a shared FNORM
    # tag using the original raw major preserved in the decoder record.
    status = r(34, 2)
    prec = f"(if {bits(37, 1)} = 1 then 2#8 else {r(36, 1)})"
    general = f"{r(27)} ++ 0#24 ++ {status} ++ {prec}"
    short = f"{r(27, 6)} ++ 0#24 ++ {status} ++ {prec}"
    for sub, family, major in ((False, "fma", 8), (True, "fms", 10)):
        base = f"({bits(37, 4)} = {major} ∨ ({bits(37, 4)} = {major + 1} ∧ {bits(36, 1)} = 0))"
        addend_zero = f"{bits(13, 7)} = 0"
        multiplier_one = f"{bits(27, 7)} = 1"
        long_key = (family, family + ".pc.sf", "F1", 1)
        yield long_key, Row(
            family.upper(), "f", (), r(13), r(20), metadata=general,
            condition=f"{base} ∧ ¬ ({multiplier_one})" + (f" ∧ ¬ ({addend_zero})" if not sub else ""))
        name = "fsub" if sub else "fadd"
        yield long_key, Row(
            name.upper(), "f", (), r(20) if sub else r(13), r(13) if sub else r(20), metadata=short,
            condition=f"{base} ∧ {multiplier_one} ∧ ¬ ({addend_zero})")
        norm = Row(
            "FNORM", "f", (), r3=r(20), metadata=short,
            condition=f"{base} ∧ {multiplier_one} ∧ {addend_zero}",
            keep=f"fun decoded => decoded.extractLsb' 335 4 == {major} || "
                 f"decoded.extractLsb' 335 4 == {major + 1}")
        yield long_key, norm
        # fadd/fsub do not restrict f2. fmpy does not restrict f4.
        yield (name, name + ".pc.sf", "pseudo-op", 1), Row(
            name.upper(), "f", (), r(20) if sub else r(13), r(13) if sub else r(20), metadata=short,
            condition=f"{base} ∧ {multiplier_one} ∧ ¬ ({addend_zero})")
        yield (name, name + ".pc.sf", "pseudo-op", 1), norm
        if not sub:
            mul = Row("FMPY", "f", (), r(20), r(27), metadata=short,
                      condition=f"{base} ∧ {addend_zero} ∧ ¬ ({multiplier_one})")
            yield long_key, mul
            yield ("fmpy", "fmpy.pc.sf", "pseudo-op", 1), mul
            yield ("fmpy", "fmpy.pc.sf", "pseudo-op", 1), norm
            yield ("fnorm", "fnorm.pc.sf", "pseudo-op", 1), norm
            yield ("fcvt.xuf", "fcvt.xuf.pc.sf", "pseudo-op", 1), norm


def transfer_rows():
    # SDM 3:319–323, 3:340, and 3:343. The shared transfer tags
    # distinguish I/M selection in the packed decoder unit field.
    for unit, major, ext, fmt, idx, pseudo_idx, opcode in (
        ("i", 0, 0x2A, "I26", 5, 2, "MOV_GRAR"),
        ("i", 0, 0x0A, "I27", 6, 3, "MOV_IMMAR"),
        ("i", 0, 0x32, "I28", 4, 1, "MOV_ARGR"),
        ("m", 1, 0x2A, "M29", 8, 2, "MOV_GRAR"),
        ("m", 0, 0x28, "M30", 9, 3, "MOV_IMMAR"),
        ("m", 1, 0x22, "M31", 7, 1, "MOV_ARGR"),
    ):
        row = Row(opcode, unit, ((37, 4, major), (33, 3, 0), (27, 6, ext)), r2=r(20),
                  imm=imm((36, 1), (13, 7)) if opcode == "MOV_IMMAR" else "0",
                  destination=r(13) if opcode == "MOV_GRAR" else r(6) if opcode == "MOV_ARGR" else "0",
                  keep=f"fun decoded => decoded.extractLsb' 362 32 == ({unit}Unit.zeroExtend 32)")
        yield ("mov-ar", "mov." + unit, fmt, idx), row
        yield ("mov-ar", "mov", "pseudo-op", pseudo_idx), row
    for ret in (0, 1):
        # Table 4-27 leaves hint value 3 unused. The encoding remains valid.
        yield ("mov-br", "mov.ret.mwh.ih" if ret else "mov.mwh.ih", "I21", 3 + ret), Row(
            "MOV_GRBR", "i", ((37, 4, 0), (33, 3, 7), (22, 1, ret)), r2=r(6, 3), destination=r(13),
            keep=f"fun decoded => decoded.getLsbD 320 == {str(bool(ret)).lower()}")
    # I21's no-tag pseudo-op uses the non-return, no-hint form with tag 0.
    yield ("mov-br", "mov", "pseudo-op", 2), Row(
        "MOV_GRBR", "i", ((37, 4, 0), (33, 3, 7), (24, 9, 0), (23, 1, 0), (22, 1, 0), (20, 2, 1)),
        r2=r(6, 3), destination=r(13),
        keep="fun decoded => (decoded.extractLsb' 322 9 == 0) && (decoded.extractLsb' 318 4 == 1)")
    # Both general-register speculation-check placements carry a signed
    # displacement. The sole floating form sets the check-FP operand.
    chk_imm = f"({cat((36, 1), (20, 13), (6, 7))} ++ 0#4).signExtend 64"
    for unit, major, ext, mnemonic, fmt, idx in (
        ("i", 0, 1, "chk.s.i", "I20", 2), ("m", 1, 1, "chk.s.m", "M20", 3),
        ("m", 1, 3, "chk.s", "M21", 4),
    ):
        row = Row("CHK_S", unit, ((37, 4, major), (33, 3, ext)), r2=r(13), imm=chk_imm,
                  tail=1026 if ext == 3 else 2, destination="0",
                  keep=f"fun decoded => (decoded.extractLsb' 362 32 == ({unit}Unit.zeroExtend 32)) && "
                       f"(decoded.getLsbD 10 == {str(ext == 3).lower()})")
        yield ("chk", mnemonic, fmt, idx), row
        if ext == 1:
            yield ("chk", "chk.s", "pseudo-op", 1), row
    for opcode, ext in (("MOV_GRRR", 0), ("MOV_GRDBR_INDEXED", 1), ("MOV_GRIBR_INDEXED", 2),
                        ("MOV_GRPKR_INDEXED", 3), ("MOV_GRPMC_INDEXED", 4), ("MOV_GRPMD_INDEXED", 5)):
        yield ("mov-indirect", "mov", "M42", 2), Row(
            opcode, "m", ((37, 4, 1), (33, 3, 0), (27, 6, ext)), destination=r(13),
            r2=r(20) if ext == 0 else "0", r3="0" if ext == 0 else r(20))
    yield ("hint", "hint.i", "I18", 2), Row(
        "HINT_I", "i", ((37, 4, 0), (33, 3, 0), (27, 6, 1), (26, 1, 1)), destination="0",
        imm=f"{cat((36, 1), (6, 20))}.zeroExtend 64")
    yield ("hint", "hint.b", "B9", 3), Row(
        "HINT_B", "b", ((37, 4, 2), (27, 6, 1)), destination="0",
        imm=f"{cat((36, 1), (6, 20))}.zeroExtend 64")


def branch_and_test_rows():
    # Volume 3 Tables 4-47–4-54 put branch hints in raw, and Table
    # 4-74 specifies the sign-extended bundle displacement.
    displacement = f"({cat((36, 1), (13, 20))} ++ 0#4).signExtend 64"
    branch_form = "br.btype.bwh.ph.dh"
    pseudo_form = "br.ph.dh"
    unconditional = ("fun decoded => (decoded.extractLsb' 218 8 == 0) && "
                     "(decoded.extractLsb' 331 2 == 0)")
    for kind, opcode in ((0, "COND"), (2, "WEXIT"), (3, "WTOP"), (5, "CLOOP"), (6, "CEXIT"), (7, "CTOP")):
        base = ((37, 4, 4), (6, 3, kind))
        counted = kind >= 5
        yield ("br", branch_form, "B2" if counted else "B1", 3 if counted else 1), Row(
            "BR_" + opcode, "b", base + (((0, 6, 0),) if counted else ()),
            imm=displacement, destination="0")
        if kind == 0:
            yield ("br", pseudo_form, "pseudo-op", 4), Row(
                "BR_COND", "b", base + ((0, 6, 0), (33, 2, 0)),
                imm=displacement, destination="0", keep=unconditional)
    for kind, extension, opcode in ((0, 0x20, "INDIRECT"), (1, 0x20, "IA"), (4, 0x21, "RET")):
        base = ((37, 4, 0), (27, 6, extension), (6, 3, kind))
        metadata = f"0#24 ++ {r(13, 3)} ++ 0#16"
        yield ("br", branch_form, "B4", 5), Row(
            "BR_" + opcode, "b", base + (((0, 6, 0),) if kind == 1 else ()),
            destination="0", metadata=metadata)
        if kind == 0:
            yield ("br", pseudo_form, "pseudo-op", 7), Row(
                "BR_INDIRECT", "b", base + ((0, 6, 0), (33, 2, 0)),
                destination="0", metadata=metadata, keep=unconditional)
    for (major, opcode, fmt, idx) in ((5, "BR_CALL", "B3", 2), (1, "BR_CALL_INDIRECT", "B5", 6)):
        target = r(13, 3) if major == 1 else "0#8"
        yield ("br", branch_form, fmt, idx), Row(
            opcode, "b", ((37, 4, major),), imm=displacement if major == 5 else "0",
            destination="0", metadata=f"0#16 ++ {r(6, 3)} ++ {target} ++ 0#16")
    # B6/B7 have branch prediction operands but no qualifying predicate.
    # The decoder retains their target/tag/hint fields in the raw slot.
    for major, extension, mnemonic, fmt, index in (
        (7, None, "brp.ipwh.ih", "B6", 1),
        (2, 0x10, "brp.indwh.ih", "B7", 2),
        (2, 0x11, "brp.ret.indwh.ih", "B7", 3),
    ):
        fields = ((37, 4, major),)
        keep = f"fun decoded => (decoded.extractLsb' 335 4 == {major})"
        if extension is not None:
            fields += ((27, 6, extension),)
            keep += f" && (decoded.extractLsb' 325 6 == {extension})"
        yield ("brp", mnemonic, fmt, index), Row(
            "BRP", "b", fields, qualifier="0", destination="0", keep=keep)
    # Table 4-23 and 3:317–318 distinguish opcode c from the parallel
    # compare selector. In the nonparallel mode c means .unc.
    pmeta = f"{r(6, 6)} ++ {r(27, 6)} ++ 0#32"
    for mnemonic, fmt, selector, op, imm_value in (
        ("tbit", "I16", ((13, 1, 0),), r(20), f"({bits(14, 6)}).zeroExtend 64"),
        ("tnat", "I17", ((13, 1, 1), (19, 1, 0)), r(20), "0"),
        ("tf", "I30", ((13, 1, 1), (19, 1, 1), (20, 7, 0)), "0", f"32 + ({bits(14, 5)}).zeroExtend 64"),
    ):
        is_parallel = f"({bits(33, 1)} = 1 ∨ {bits(36, 1)} = 1)"
        t = f"({cat((33, 1), (36, 1))}.zeroExtend 82 <<< 18)"
        u = f"(if {is_parallel} then 0#82 else ({bits(12, 1)}).zeroExtend 82 <<< 12)"
        for nonzero in (False, True):
            test = f"({is_parallel} ∧ {bits(12, 1)} = 1)"
            yield (mnemonic, mnemonic + ".trel.ctype", fmt, 1), Row(
                mnemonic.upper() + ("_NZ" if nonzero else "_Z"), "i", ((37, 4, 5), (34, 2, 0)) + selector,
                r3=op, imm=imm_value, tail=f"2#82 + {t} + {u}", condition=test if nonzero else "¬ " + test,
                destination="0", metadata=pmeta)


def memory_rows():
    # SDM Volume 3 Tables 4-34–4-38 and 248699-014 Tables 4-30–4-33.
    # The cache hints remain in raw. Assigned and unused hints preserve
    # functional semantics, even when their performance effect differs.
    load_types = ((0, "", False), (1, "S", False), (2, "A", False), (3, "SA", False),
                  (4, "", False), (5, "", True), (8, "C_CLR", False), (9, "C_NC", False), (10, "C_CLR", True))
    for (mode, fmt, mnemonic, index), (width, byte_count), (completer, suffix, acquire) in product(
            ((0, "M1", "ldsz.ldtype.ldhintx", 1), (1, "M2", "ldsz.ldtype.ldhint", 2),
             (2, "M3", "ldsz.ldtype.ldhint", 3)),
            enumerate((1, 2, 4, 8)), load_types):
        yield ("ld", mnemonic, fmt, index), load_row(
            f"LD{byte_count}{suffix}", mode, 4 * completer + width, acquire=acquire)
    for mode, fmt, mnemonic, index in (
        (0, "M1", "ld8.fill.ldhintx", 6), (1, "M2", "ld8.fill.ldhint", 7), (2, "M3", "ld8.fill.ldhint", 8),
    ):
        yield ("ld", mnemonic, fmt, index), load_row("LD8FILL", mode, 27)
    for (mode, fmt, mnemonic, index), (width, byte_count), release in product(
            ((0, "M4", "stsz.sttype.sthintx", 1), (2, "M5", "stsz.sttype.sthint", 2)),
            enumerate((1, 2, 4, 8)), (False, True)):
        fields = ((37, 4, 4), (36, 1, 0), (27, 1, 0)) if not mode else ((37, 4, 5),)
        fields += ((30, 6, 48 + width + 4 * int(release)),)
        immediate = imm((36, 1), (27, 1), (6, 7)) if mode == 2 else "0"
        tail = 2 + (int(release) << 13) + ((mode == 2) << 15)
        yield ("st", mnemonic, fmt, index), Row(
            f"ST{byte_count}" + ("REL" if release else ""), "m", fields, r(13), r(20),
            immediate, tail=tail, destination="0" if mode else r(6), keep=memory_kind(mode))
    for mode, fmt, mnemonic, index in ((0, "M4", "st8.spill.sthintx", 4), (2, "M5", "st8.spill.sthint", 5)):
        fields = ((37, 4, 4), (36, 1, 0), (27, 1, 0)) if not mode else ((37, 4, 5),)
        yield ("st", mnemonic, fmt, index), Row(
            "ST8SPILL", "m", fields + ((30, 6, 59),), r(13), r(20),
            imm((36, 1), (27, 1), (6, 7)) if mode else "0",
            tail=2 + ((mode == 2) << 15), destination="0" if mode else r(6), keep=memory_kind(mode))
    for (mode, fmt), (width, extension, idx), (completer, flags) in product(
            ((0, "M9"), (1, "M7"), (2, "M8")),
            ((0, "E", 1), (1, "8", 4), (2, "S", 1), (3, "D", 1)),
            ((0, 0), (1, 8), (2, 4), (3, 12), (8, 3), (9, 2))):
        mnemonic = "ldf8.fldtype.ldhint" if idx == 4 else "ldffsz.fldtype.ldhint"
        yield ("ldf", mnemonic, fmt, idx + mode), load_row(
            f"LDF{extension}", mode, 4 * completer + width, floating=True, fp_flags=flags)
    for mode, fmt in ((0, "M9"), (1, "M7"), (2, "M8")):
        yield ("ldf", "ldf.fill.ldhint", fmt, 7 + mode), load_row("LDF_FILL", mode, 27, floating=True)
    for mode, (width, extension, idx), (completer, flags) in product(
            (0, 1), ((1, "8", 5), (2, "S", 1), (3, "D", 3)),
            ((0, 0), (1, 8), (2, 4), (3, 12), (8, 3), (9, 2))):
        fields = ((37, 4, 6), (36, 1, mode), (27, 1, 1), (30, 6, 4 * completer + width))
        yield ("ldfp", f"ldfp{extension.lower()}.fldtype.ldhint", "M12" if mode else "M11", idx + mode), Row(
            "LDFP" + extension, "m", fields, r(13), r(20),
            str(8 if width == 2 else 16) if mode else "0", tail=2 + (mode << 15) + (flags << 6),
            keep=f"fun decoded => ({memory_kind(2 if mode else 0)}) decoded && "
                 f"(decoded.extractLsb' 330 4 == {completer})")
    # The complete optional forms carry CPUID[4].ao. Two ordering rows
    # share each decoder tag, but have distinct ordering flags.
    for release in (False, True):
        for opcode, ext, flag, mnemonic, idx in (
            ("LD16", 40, 14, "ld16.acq.ldhintx" if release else "ld16.ldhintx", 5 if release else 4),
            ("ST16", 48, 13, "st16.sttype.sthintx", 3),
            ("CMP8XCHG16", 32, 13 if release else 14, "cmp8xchg16.sem.ldhint", 2),
        ):
            ext += 4 * int(release)
            gate = f"!decoded.getLsbD {flag}" if opcode == "LD16" and not release else f"decoded.getLsbD {flag}"
            if opcode == "ST16" and not release:
                gate = "!decoded.getLsbD 13"
            row = semaphore_row(opcode, ext, acquire=(opcode == "LD16" and release or
                                opcode == "CMP8XCHG16" and not release),
                                release=release and opcode != "LD16", keep=f"fun decoded => {gate}")
            if opcode == "LD16":
                row = Row(opcode, row.unit, row.fields, r3=row.r3, tail=row.tail, keep=row.keep, feature_bit=2)
            elif opcode == "ST16":
                row = Row(opcode, row.unit, row.fields, row.r2, row.r3, tail=row.tail,
                          keep=row.keep, destination="0", feature_bit=2)
            else:
                row = Row(opcode, row.unit, row.fields, row.r2, row.r3, tail=row.tail, keep=row.keep, feature_bit=2)
            yield ({"LD16": "ld", "ST16": "st", "CMP8XCHG16": "cmpxchg"}[opcode], mnemonic,
                   {"LD16": "M1", "ST16": "M4", "CMP8XCHG16": "M16"}[opcode], idx), row
    # M16/M17 select memory ordering in x6, with the increment from i2b and s.
    for width, byte_count in enumerate((1, 2, 4, 8)):
        yield ("xchg", "xchgsz.ldhint", "M16", 1), semaphore_row("XCHG" + str(byte_count), 8 + width, acquire=True)
        for release in (False, True):
            ext = width + (4 if release else 0)
            yield ("cmpxchg", "cmpxchgsz.sem.ldhint", "M16", 1), semaphore_row(
                "CMPXCHG" + str(byte_count), ext, acquire=not release, release=release,
                keep=f"fun decoded => decoded.getLsbD {13 if release else 14}")
    for width, byte_count in ((2, 4), (3, 8)):
        for release in (False, True):
            ext = 16 + width + 4 * int(release)
            yield ("fetchadd", f"fetchadd{byte_count}.sem.ldhint", "M17", width - 1), semaphore_row(
                "FETCHADD" + str(byte_count), ext, acquire=not release, release=release, immediate=True,
                keep=f"fun decoded => decoded.getLsbD {13 if release else 14}")


def memory_kind(mode):
    if mode == 0:
        return "fun decoded => !decoded.getLsbD 16 && !decoded.getLsbD 15"
    return f"fun decoded => decoded.getLsbD {17 - mode}"


def load_row(opcode, mode, extension, *, acquire=False, floating=False, fp_flags=0):
    if mode == 2:
        fields = ((37, 4, 7 if floating else 5),)
    else:
        fields = ((37, 4, 6 if floating else 4), (36, 1, mode), (27, 1, 0))
    fields += ((30, 6, extension),)
    immediate = imm((36, 1), (27, 1), (13, 7)) if mode == 2 else "0"
    tail = 2 + (acquire << 14) + ((mode == 1) << 16) + ((mode == 2) << 15) + (fp_flags << 6)
    keep = f"fun decoded => ({memory_kind(mode)}) decoded"
    # LD/LD.CLRA may share a C tag with an acquire or bias encoding.
    # The selector differentiates the bias and normal views of the tag.
    if not floating and opcode != "LD8FILL" and (extension >= 16 or opcode in ("LD1", "LD2", "LD4", "LD8")):
        keep += f" && (decoded.extractLsb' 328 6 == {extension})"
    if floating:
        keep += f" && (decoded.extractLsb' 330 4 == {extension >> 2})"
    return Row(opcode, "m", fields, r(13) if mode == 1 or (mode == 0 and not floating) else "0", r(20),
               immediate, tail=tail, keep=keep)


def semaphore_row(opcode, extension, *, acquire=False, release=False, immediate=False, keep="fun _ => true"):
    fields = ((37, 4, 4), (36, 1, 0), (27, 1, 1), (30, 6, extension))
    count = bits(13, 2)
    magnitude = f"(if {count} = 3 then 1#64 else (16#64 >>> ({count}).zeroExtend 64))"
    displacement = f"if {bits(15, 1)} = 1 then 0 - {magnitude} else {magnitude}"
    return Row(opcode, "m", fields, "0" if immediate else r(13), r(20),
               displacement if immediate else "0", tail=2 + (acquire << 14) + (release << 13), keep=keep)


def direct_rows():
    # The effective catalog retains the historical M48 hint alongside
    # M49. The old format includes bits 11:10 in its 21-bit immediate.
    yield ("hint", "hint.m", "M48", 4), Row(
        "HINT_M", "m", ((37, 4, 0), (33, 3, 0), (27, 6, 1), (26, 1, 1)),
        imm=f"{cat((36, 1), (6, 20))}.zeroExtend 64", destination="0", direct=True)
    # The no-update FP store selectors have a separate refutation.
    # The immediate-update M10 form has its own semantic update flag.
    for extension, suffix, name, idx in (
        (0x30, "E", "stffsz", 2), (0x31, "8", "stf8", 4), (0x32, "S", "stffsz", 2),
        (0x33, "D", "stffsz", 2), (0x3B, "_SPILL", "stf.spill", 6),
    ):
        yield ("stf", name + ".sthint", "M10", idx), Row(
            "STF" + suffix, "m", ((37, 4, 7), (30, 6, extension)), r(13), r(20),
            imm((36, 1), (27, 1), (6, 7)), destination="0", tail=2 + (1 << 15),
            keep=memory_kind(2), direct=True)
    # M27 is distinguished by the decoded FP-register invalidate flag.
    # M26 (with that flag clear) conflicts with the DAHR selector.
    yield ("invala", "invala.e", "M27", 3), Row(
        "INVALAT", "m", ((37, 4, 0), (33, 3, 0), (27, 6, 19)), tail=1026,
        keep="fun decoded => decoded.getLsbD 10", direct=True)


def supplemental_rows():
    # SDM 3:341 and Table 4-74. x3 selects GR/FR and optional ALAT clear.
    for fp, clear in product((False, True), repeat=2):
        selector = 4 + 2 * fp + clear
        yield ("chk", "chk.a.aclr", "M23" if fp else "M22", 6 if fp else 5), Row(
            "CHK_A_CLR" if clear else "CHK_A", "m", ((37, 4, 0), (33, 3, selector)),
            r2=r(6), imm=f"({cat((36, 1), (13, 20))} ++ 0#4).signExtend 64",
            destination="0", tail=2 + (fp << 10), supplemental=True,
            keep=f"fun decoded => decoded.getLsbD 10 == {str(fp).lower()}")
    # SDM 3:346–347, M38–M40. The immediately encoded privilege level
    # is meaningful only for the .imm/.fault cases.
    for sense, kind in enumerate(("r", "w")):
        opcode = ("PROBE_R" if not sense else "PROBE_W")
        base = ((37, 4, 1), (33, 3, 0))
        privilege = f"({bits(13, 2)}).zeroExtend 64"
        yield ("probe", "probe." + kind, "M38", sense + 1), Row(
            opcode, "m", base + ((27, 6, 0x38 + sense),), r(13), r(20),
            supplemental=True, keep="fun decoded => !decoded.getLsbD 4 && !decoded.getLsbD 5")
        yield ("probe", "probe." + kind, "M39", sense + 3), Row(
            opcode, "m", base + ((27, 6, 0x18 + sense),), r3=r(20), imm=privilege,
            tail=18, supplemental=True, keep="fun decoded => decoded.getLsbD 4 && !decoded.getLsbD 5")
        yield ("probe", "probe." + kind + ".fault", "M40", sense + 5), Row(
            opcode, "m", base + ((27, 6, 0x32 + sense),), r3=r(20), imm=privilege,
            tail=50, destination="0", supplemental=True, keep="fun decoded => decoded.getLsbD 5")
    yield ("probe", "probe.rw.fault", "M40", 7), Row(
        "PROBE_RW", "m", ((37, 4, 1), (33, 3, 0), (27, 6, 0x31)), r3=r(20),
        imm=f"({bits(13, 2)}).zeroExtend 64", tail=50, destination="0", supplemental=True)
    # 248699-014 227–228. M51 and M52 divide x6=2C at bit 19.
    for mode, extension in product(range(3), range(0x2C, 0x30)):
        if mode == 0:
            if extension == 0x2C:
                mnemonic, fmt, idx = "lfetch.lfhint", "M51", 1
            elif extension == 0x2E:
                mnemonic, fmt, idx = "lfetch.fault.lfhint", "M13", 2
            else:
                mnemonic, fmt, idx = "lfetch.lftype.excl.lfhint", "M13", 5
        else:
            mnemonic = "lfetch.lftype" + (".excl" if extension & 1 else "") + ".lfhint"
            fmt = "M14" if mode == 1 else "M15"
            idx = 2 + mode + (3 if extension & 1 else 0)
        fields = ((37, 4, 6), (36, 1, mode), (27, 1, 0)) if mode < 2 else ((37, 4, 7),)
        fields += ((30, 6, extension),)
        if not mode and extension == 0x2C:
            fields += ((19, 1, 0),)
        yield ("lfetch", mnemonic, fmt, idx), Row(
            "LFETCH_FAULT" if extension >= 0x2E else "LFETCH", "m", fields,
            r(13) if mode == 1 else "0", r(20),
            imm((36, 1), (27, 1), (13, 7)) if mode == 2 else "0",
            tail=2 + ((mode == 1) << 16) + ((mode == 2) << 15), destination="0", supplemental=True,
            keep=f"fun decoded => ({memory_kind(mode)}) decoded && (decoded.extractLsb' 328 6 == {extension})")
    # M44 / Table 4-74.
    yield ("sum", "sum", "M44", 1), Row(
        "SUM_UM", "m", ((37, 4, 0), (33, 3, 0), (27, 4, 4)),
        imm=f"{cat((36, 1), (31, 2), (6, 21))}.zeroExtend 64", destination="0", supplemental=True)


def groups():
    grouped = {}
    tables = (
        alu_rows, multimedia_rows, integer_rows, bitfield_rows, compare_rows, system_rows,
        floating_rows, floating_misc_rows, floating_alias_rows, transfer_rows,
        branch_and_test_rows, memory_rows, direct_rows, supplemental_rows,
    )
    for group in tables:
        for (family, mnemonic, form, index), row in group():
            key = f"sdm-form:{family}:{mnemonic}:{form}:{index}"
            grouped.setdefault(key, []).append(row)
    return grouped


def identifiers(key):
    return key.removeprefix("sdm-form:").replace("-", "_").replace(".", "_").replace(":", "_")


def decoder(row, namespace=""):
    if row.supplemental:
        return f"({namespace}cBundle {namespace}remaining{row.opcode} {namespace}pair{row.opcode})"
    return f"{namespace}bundle{row.opcode}"


def contracts(namespace=""):
    for key, rows in groups().items():
        name = identifiers(key)
        clauses = []
        for n, row in enumerate(rows):
            if row.direct:
                expected = (f"{namespace}sdmPairBundle {namespace}sdm_{name}_{n} "
                            "(fun _ _ _ => 0) low high address index")
            else:
                expected = f"{namespace}sdmOrdinaryBundle {namespace}sdm_{name}_{n} low high address index"
            keep = row.keep.replace("mUnit", f"{namespace}mUnit").replace("iUnit", f"{namespace}iUnit")
            observed = f"{namespace}sdmRowView {decoder(row, namespace)} ({keep}) low high address index"
            clauses.append(f"{observed} = {expected}")
            if row.feature_bit is not None:
                function = "aoFault" if row.feature_bit == 2 else "integerFeatureFault"
                gate = f"{namespace}{function}{row.opcode} low high address index cpuid4 qualifies"
                view_gate = f"({keep}) ({namespace}bundle{row.opcode} low high address index)"
                clauses.append(f"(∀ (cpuid4 : BitVec 64) qualifies, ({view_gate} && {gate}) =\n"
                               f"      (({expected}).getLsbD 394 && (qualifies && !cpuid4.getLsbD {row.feature_bit})))")
        yield key, name, "∀ low high address index,\n    " + " ∧\n    ".join(clauses)


UNFOLD = (
    "aOpcode, formUnit, aUnit, aEncoding, aRecord, aRecordTail, aQualifier, aR1, aR2, aR3, "
    "aImm, aPred, aBranchRegister, aStatusField, aFpPrecision, aPredUpdate, updateByRegister, "
    "updateByImmediate, memAcquire, memRelease, aUnc, aClearP2, aCheckFp, fpLoadAttributes, "
    "iTestEncoding, iTestParallel, fpLoadRow, hasExtension, inc3, imm9, f1Encoding, fpMergeAliasEncoding, memorySystemEncoding, branchEncoding, compareEncoding, reg, imm8, imm14, imm22, iMajorSeven, iSevenFields, mux1Type, multiplyShiftCount, iCell, "
    "iShiftCells, iShiftImmediate, iShiftR2, iShiftR3, iRegisterCount, iBitfieldEncoding, "
    "bitfieldImm, packBitfield, iMiscEncoding, iMiscImm, sdmRowRecord, iUnit, mUnit, bUnit, fUnit"
)


def generate(opcodes, forms, *, supplemental=False, layout=False, refuted=()):
    def available(row):
        if row.supplemental:
            return supplemental
        return row.opcode in (refuted if row.direct else opcodes)

    artifacts = [(key, rows) for key, rows in groups().items() if all(map(available, rows))]
    if not artifacts and not layout:
        return []
    body = [(Path(__file__).with_name("SdmForm.lean.inc")).read_text(encoding="utf-8"),
            "namespace FullDecodeImplementation\nopen FullDecodeSpec\n"
            "set_option maxRecDepth 16384\nset_option maxHeartbeats 0"]
    if layout or any(row.direct for _, rows in artifacts for row in rows):
        body.append(Path(__file__).with_name("SdmSpecial.lean.inc").read_text(encoding="utf-8"))
    if supplemental:
        body.append(Path(__file__).with_name("SdmRemaining.lean.inc").read_text(encoding="utf-8"))
    types = {key: statement for key, _, statement in contracts()}
    for key, rows in artifacts:
        name = identifiers(key)
        parts = []
        for n, row in enumerate(rows):
            part = f"sdm_{name}_{n}"
            terms = [f"(unit = mUnit ∨ unit = iUnit)" if row.unit == "a" else f"unit = {row.unit}Unit"]
            terms += [f"{bits(low, width)} = {value}" for low, width, value in row.fields]
            if row.condition:
                terms.append(row.condition)
            condition = " ∧ ".join(terms)
            if row.supplemental:
                premise = f"expected{row.opcode}"
                rewrite = f"{premise}, record, checkDisplacement, probeImmediate, prefetchImmediate, maskImmediate, reg, mUnit, sdmRowRecord"
            elif row.direct:
                premise = f"c{row.opcode}"
                rewrite = f"c{row.opcode}, p{row.opcode}, o{row.opcode}, sdmRowRecord, mUnit"
            else:
                premise = f"aOpcode mUnit iUnit bUnit fUnit ({forms[row.opcode]})"
                rewrite = UNFOLD
            body.append(f"""def {part} : InstructionRow := fun unit raw address slot =>
  if {condition} then
    sdmRowRecord unit raw address slot ({row.qualifier}) ({row.destination}) ({row.r2}) ({row.r3}) ({row.metadata}) ({row.imm}) ({row.tail})
  else 0

theorem {part}_matches (unit : UnitCode) (raw : Slot) (address : Word) (slot : BitVec 8) :
    (let decoded := {premise} unit raw address slot
     if ({row.keep}) decoded then decoded else 0) = {part} unit raw address slot := by
  dsimp only [{part}, {rewrite}]
  bv_decide""")
            if row.supplemental:
                body.append(f"""theorem {part}_no_pair (raw : Slot) (address : Word) :
    {part} lUnit raw address 1 = 0 := by
  dsimp only [{part}, lUnit, mUnit]
  bv_decide""")
                part_proof = (f"sdmRowOfRemaining remaining{row.opcode} pair{row.opcode} ({row.keep}) "
                              f"expected{row.opcode} {part} remaining{row.opcode}_bundle "
                              f"{part}_matches {part}_no_pair low high address index")
            elif row.direct:
                body.append(f"""theorem {part}_pair_absent (code : BitVec 5) (l m x : Slot) (address : Word)
    (_mlx : code = 4 ∨ code = 5) :
    (let decoded := cMlx{row.opcode} code l m x address
     if ({row.keep}) decoded then decoded else 0) = 0 := by
  dsimp only [cMlx{row.opcode}]
  bv_decide

theorem {part}_solo_absent (code : BitVec 5) (l m x : Slot) (address : Word)
    (_mlx : code = 4 ∨ code = 5) (_notSkipped : cPairSkip code l m x address = false) :
    (let decoded := c{row.opcode} xUnit x address 2
     if ({row.keep}) decoded then decoded else 0) = 0 := by
  dsimp only [c{row.opcode}, p{row.opcode}, o{row.opcode}, xUnit]
  bv_decide""")
                part_proof = (f"sdmRowOfLayout c{row.opcode} cMlx{row.opcode} ({row.keep}) {part} "
                              f"(fun _ _ _ => 0) {part}_matches {part}_pair_absent {part}_solo_absent "
                              "low high address index")
            else:
                part_proof = (f"sdmRowOfBundle ({forms[row.opcode]}) bundle{row.opcode} ({row.keep}) "
                              f"{part} {row.opcode}_complete {part}_matches low high address index")
            parts.append(part_proof)
            if row.feature_bit is not None:
                parts.append(f"""by
      have record_eq := {part_proof}
      intro cpuid4 qualifies
      rw [{row.opcode}_withFeature.2, ← record_eq]
      rw [← ({row.opcode}_complete low high address index).1]
      exact sdmKeepPresence ({row.keep}) (bundle{row.opcode} low high address index)
        (qualifies && !cpuid4.getLsbD {row.feature_bit})""")
        body.append(f"theorem sdm_{name} : {types[key]} :=\n  fun low high address index => "
                    + "⟨" * (len(parts) > 1) + ",\n    ".join(parts) + "⟩" * (len(parts) > 1))
    return [*body, "end FullDecodeImplementation"]
