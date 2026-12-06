# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind the indexed system-register emitters and ordinary slot guards."""

from hashlib import sha256
from pathlib import Path
import re

from Integer.check import cases, compact, require, switches
from SlotControl import alu, check
from SlotControl.reify import fixed, function, numeric_macro

HERE = Path(__file__).resolve().parent

READS = {
    "MOV_CPUID_INDEXED": ("cpuid", 23, "6058377d55d9af638fbd475b2b5a9e675756369b8004b55d8eebc6b418eeab29"),
    "MOV_PKRGR_INDEXED": ("pkr", 19, "09025773bc830f23797141fb264fcac6891b3908906aad6b6919ef101bc1eb38"),
    "MOV_IBRGR_INDEXED": ("ibr", 18, "db9a3f3d8ff079f60cf164c99479561129948198fc21aa2ee5af0ee62d90ef7c"),
    "MOV_DBRGR_INDEXED": ("dbr", 17, "db9a3f3d8ff079f60cf164c99479561129948198fc21aa2ee5af0ee62d90ef7c"),
    "MOV_PMCGR_INDEXED": ("pmc", 20, "f74ac99271eef78f2006b169793a031c978e1832f028997dc30ca44a84f0d55e"),
    "MOV_PMDGR_INDEXED": ("pmd", 21, "6896190edcff7e9af4889e36f958c0eeb019c9dbbd59e964185e8079ab15c7b4"),
}

HELPERS = ("read_cpuid", "mov_pkrgr_indexed_read", "read_ibr", "read_dbr",
           "read_pmc_indexed", "read_pmd_checked")


WRITES = {
    "MOV_GRPKR_INDEXED": "4889715e55e69fdd21dff73d711de3e24b528406e009c6ba8a0b80616f3116db",
    "MOV_GRIBR_INDEXED": "7fe8a19356bb5d1a8c2105136019be61a309e32b1cd6061aeb53c25e86aeabad",
    "MOV_GRDBR_INDEXED": "7fe8a19356bb5d1a8c2105136019be61a309e32b1cd6061aeb53c25e86aeabad",
    "MOV_GRPMC_INDEXED": "97dc230c06b4348ed8685e5786b0d6af2f9c800016e2777a09ad06357ae8f947",
    "MOV_GRPMD_INDEXED": "f7e547391e4e38cef4621965adc2c4ac5325a50e445361305a83d5d633d3a198",
}

MASK_WRITES = {
    "RUM": "ccbd7b3b31f807f9b400003211f30753915a480d91e40818ba2e4ec7e2281476",
    "SUM_UM": "a2211f4d71f7e39025bd642cc769a0c692fd8e7089dedeee8db7e6c753170a91",
    "MOV_GRUM": "508148260a4f40e32fe90eef09011bc65fc4a4199f2002a8d7aca5ba255bae33",
}

CONTROL = {
    "MOV_GRRR": "079816494b61ff1857e2226dad6c864228cb649bc86873e4b78c7c40863c93ae",
    "VMSW": "9bf51115d33afd18ee4989a3a1f00c17536f2cc29129b259d674ab5ac2edab0f",
}

RSE = {
    "COVER": "4b7629d74d1409765cadfc1c9e9fc15504ce047dc102e0a2dddd20ab9bd9ce90",
    "FLUSHRS": "97a519dd3721bf6329b2f9155b7e6f2fae257735d2433575d32222a5e6b6b19c",
    "LOADRS": "ecf79ea8eaebde4bb6d9f42f1dc7da5f1a634e92184eea7e430441de46a19d06",
}

OPCODES = (*READS, *WRITES, *MASK_WRITES, *CONTROL, *RSE)

HELPERS += ("cover_rse", "flushrs_rse", "loadrs_rse", "validate_rr_value", "mov_grrr_write", "mov_grpkr_indexed_write", "write_ibr", "write_dbr", "write_pmc_indexed", "write_pmd_indexed")


def generate(root):
    emitter = check.load(root, "target/ia64/translate/gen-system.c")
    fixed(emitter, "ia64_request_exit_after_bundle",
          "f8f7abcd6e6e88952c0d9a556cff11816e51d8884e9ad9e8630b5cb2279474eb")
    dispatch = switches(function(emitter, "ia64_gen_system"))[0]
    routes = cases(dispatch[2])
    opcode_table = check.load(root, "target/ia64/decode/opcode.inc")
    compact_table = compact(opcode_table)
    for op, (_, _, digest) in READS.items():
        require(sha256(compact(routes[op]).encode()).hexdigest() == digest,
                f"changed {op} typed system read emission")
        require(f"IA64_OPCODE({op},SYSTEM,true,CLEAR)" in compact_table,
                f"changed {op} system dispatch metadata")
    for op, digest in {**WRITES, **MASK_WRITES, **CONTROL, **RSE}.items():
        require(sha256(compact(routes[op]).encode()).hexdigest() == digest,
                f"changed {op} typed system write emission")
        require(f"IA64_OPCODE({op},SYSTEM,false,UNKNOWN)" in compact_table,
                f"changed {op} system dispatch metadata")
    opcodes = set(OPCODES)
    translator = check.load(root, "target/ia64/translate/translate.c")
    fixed(translator, "ia64_gen_check_register_index",
          "9eceb3eee54ad17ceee11f1c53cadce67faebf7dc7c29d6a4e821656cc2050ba")
    fixed(translator, "ia64_gen_check_reserved_bits",
          "991a62844ce1b7adaa353203d9ab874456939e705bb522956672ec4e9db3deb4")
    fixed(translator, "ia64_gen_check_cover_virtualization",
          "db606ea033bd5f2d7dbb43ece190c285afdf5cb164c12843b4bbe219ea716d34")
    fixed(translator, "ia64_gen_write_user_mask",
          "0425cd2b209e3005382606036a25b0308b0eff034c194aadcb46d60f1613500a")
    fixed(translator, "ia64_invalidate_fp_state",
          "23e52d7f7595b5abf1847129b949fbce8b1fd41c7fd4e540bfee410ed9ec1142")
    t_ops = check.load(root, "tcg/tcg-op.c")
    fixed(t_ops, "tcg_gen_extrl_i64_i32",
          "4a960f914f7cd09d577bdae85973d7f4409bfaf1c4d847d25c2b84523841b520")
    for lowering, digest in (
        ("tcg_gen_ori_i64", "6b8ffe10b5993200f000f1e7369102b18fe206f2513d19f37724a8a68cb7d1fb"),
        ("tcg_gen_or_i64", "b3984987f50bc79ad6aa01d3c49b3e39b89c52de3535bf3a65e4bfb91ce71d81"),
        ("tcg_gen_andi_i64", "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a"),
        ("tcg_gen_brcondi_i64", "ec91dc180db5825de39980783b3b8bd04b0e3212778cef80f8c9351e2136c866"),
        ("tcg_gen_brcond_i64", "f63f852171720bd13cf1d331896eeb376bc702d899ad4422fabe081d6423ea2b"),
        ("tcg_gen_extract_i64", "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132"),
    ):
        fixed(t_ops, lowering, digest)
    ordinal = {op: i for i, op in enumerate(re.findall(r"IA64_OPCODE\((\w+),", opcode_table))}
    privileged = {"MOV_GRRR", "MOV_PKRGR_INDEXED", "MOV_IBRGR_INDEXED", "MOV_DBRGR_INDEXED", "MOV_PMCGR_INDEXED"}
    for name, digest in alu.CLASSIFIERS.items():
        body = fixed(translator, name, digest)
        tags = set(re.findall(r"IA64_OP_(\w+)", body))
        if name == "ia64_insn_is_privileged":
            expected = privileged | set(WRITES)
        elif name == "ia64_insn_must_start_group":
            expected = {"FLUSHRS", "LOADRS"}
        elif name == "ia64_insn_must_end_group":
            expected = {"COVER"}
        elif name == "ia64_insn_has_reserved_mask_field":
            expected = {"RUM", "SUM_UM"}
        else:
            expected = set()
        require(opcodes.intersection(tags) == expected,
                f"changed indexed register classification in {name}")
        for first, last in re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", body):
            require(not any(ordinal[first] <= ordinal[op] <= ordinal[last] for op in opcodes),
                    f"indexed access enters additional opcode range in {name}")
    header = check.load(root, "target/ia64/cpu.h")
    fixed(header, "ia64_pkr_mask",
          "ed54a6c385e7b051fc7b1749862aae0428c417443706ec23829f3d8cf660c51e")
    fixed(header, "ia64_pkr_key_mask",
          "7a2a5be3000b6df3023cb3f6a8ca04b751e42f0a414193dcc14fbfbe74a9cf76")
    for bit, flag in enumerate(("VALID", "WD", "RD", "XD")):
        require(numeric_macro(header, f"IA64_PKR_{flag}", r"\(1ULL\s*<<\s*(\d+)\)") == bit,
                f"changed PKR flag {flag}")
    require(numeric_macro(header, "IA64_PKR_KEY_SHIFT", r"(\d+)") == 8,
            "changed PKR key location")
    require(re.search(r"(?m)^#define[ \t]+IA64_PSR_UM_WRITABLE_MASK[ \t]+0x3eULL[ \t]*$", header) is not None,
            "changed PSR user-writable fields")
    for name, shift in (("SP", 20), ("UP", 2)):
        require(numeric_macro(header, f"IA64_PSR_{name}", r"\(1ULL\s*<<\s*(\d+)\)") == shift,
                f"changed PSR.{name} bit position")
    for flag, bit in (("BE", 1), ("MFL", 4), ("MFH", 5)):
        require(numeric_macro(header, f"IA64_PSR_{flag}", r"\(1ULL\s*<<\s*(\d+)\)") == bit,
                f"changed PSR.{flag} bit position")
    context = compact(check.load(root, "target/ia64/translate/translate.h"))
    require(all(field in context for field in ("boolbe_data;", "boolexit_after_bundle;",
                                                "uint8_twritten_sets;")),
            "changed translation-state fields for user masks")
    require(numeric_macro(header, "IA64_PSR_CPL_MASK", r"\(3ULL << (\d+)\)") == 32,
            "changed COVER CPL guard")
    require(numeric_macro(header, "IA64_PSR_VM", r"\(1ULL << (\d+)\)") == 46,
            "changed COVER VM guard")
    default_key_width = numeric_macro(header, "IA64_IMPL_KEY_BITS", r"(\d+)")
    require(0 <= default_key_width < 64, "default PKR key width exceeds the C shift domain")
    cpu = check.load(root, "target/ia64/cpu.c")
    defaults = re.findall(r"->key_bits\s*=\s*([^;]+);", cpu)
    require(defaults == ["IA64_IMPL_KEY_BITS", "model->key_bits"],
            "changed PKR CPU class key-width projection")
    widths = re.findall(r"\.key_bits\s*=\s*([^,]+),", cpu)
    require(widths and all(width == "IA64_IMPL_KEY_BITS" or
                          (width.isdecimal() and 0 <= int(width) < 64) for width in widths),
            "unsupported model PKR key width")
    for name, number in (("ILLEGAL", 2), ("VIRTUALIZATION", 33)):
        require(re.search(rf"\bIA64_EXCP_{name}\s*=\s*{number}\s*,", header) is not None,
                f"changed VMSW exception code {name}")
    code = re.search(r"\bIA64_EXCP_RESERVED_REG_FIELD\s*=\s*(\d+)\s*,", header)
    require(code is not None, "missing reserved-register-field exception")
    proof = (HERE / "SystemRegisterReadEmission.lean.inc").read_text(encoding="utf-8")
    for token, macro in (("PKR", "IA64_PKR_COUNT"), ("IBR", "IA64_IBR_IMPLEMENTED_COUNT"),
                         ("DBR", "IA64_DBR_IMPLEMENTED_COUNT")):
        proof = proof.replace(f"@{token}@", str(numeric_macro(header, macro, r"(\d+)")))
    writes = (HERE / "SystemRegisterWriteEmission.lean.inc").read_text(encoding="utf-8")
    user_masks = (HERE / "UserMaskWriteEmission.lean.inc").read_text(encoding="utf-8")
    immediate = (HERE / "UserMaskImmediateEmission.lean.inc").read_text(encoding="utf-8")
    control = (HERE / "VirtualSwitchEmission.lean.inc").read_text(encoding="utf-8")
    region = (HERE / "RegionWriteEmission.lean.inc").read_text(encoding="utf-8")
    rse = (HERE / "RseSystemEmission.lean.inc").read_text(encoding="utf-8")
    return "\n".join((proof.replace("@RESERVED@", code[1]), writes, user_masks, immediate, control, region, rse))
