#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check successful synchronous four-byte IA-64 TCG MMIO transactions."""

import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))

from Integer.check import cases, compact, function, require, stripped, switches


# A change in one of these reviewed bodies requires rechecking the mapping to
# Acceptance.lean.inc. Only successful aligned endpoint accesses are projected.
BODIES = {
    "accel/tcg/cputlb.c": {
        "do_ld4_mmu": "3908ffcb8e22c23640aee1aee682eff2194af2e9cfda1538f524ee3c864147f2",
        "do_st4_mmu": "fb53b5dc41c5e037218e70c05f34a3c411333da92809fe417849c1dc38b2b509",
        "do_ld_4": "78b45bc6cbccfcf833b480e94cb00acc650252aa32f8008abeb0e4eec8acdf2d",
        "do_st_4": "7bce4c283250a8b3bcf975669edf1e5e8838f164ed35298b81f5017635c68925",
        "do_ld_mmio_beN": "ecc95fc8f51d2d5fa1c60c223b3e94260e997fb8d4d0a16ba78da3bbde2415c6",
        "do_st_mmio_leN": "b29bd3faf81b46be257ba7b24541661711cb39f83dd810f844bb11ed22200c85",
        "int_ld_mmio_beN": "8b2f4fdcf278828511b133e6627145169b6749f07977041bff818e7e2fb5b2c1",
        "int_st_mmio_leN": "4047f0bd356ce66474650c3d087a1dcac742cce445ecf2e2c465d7fc0762aab5",
    },
    "accel/tcg/ldst_common.c.inc": {
        "helper_ldul_mmu": "68b1e0d928d454df2f00eb2c5b7a6f8dfab354e62a6ab9f23eb4899b6b064721",
        "helper_stl_mmu": "3d64f721f4a2a4e8f912722cf462681a8b458bed786371578f04c02397cf41c8",
    },
    "system/memory.c": {
        "memory_region_dispatch_read": "ef6d73a71f355b8fc4e03271658dfe80a7a35236c725ac2730bdfa66d4e75fd9",
        "memory_region_dispatch_read1": "84ab8f35ef5903b611a2e0baa00813e4b908fa20c12ecf7eebe3ce9317cc56e0",
        "memory_region_dispatch_write": "333fd5a6963c5114adbb120be4774784308da4becac79e130f3f31891c5ecd9f",
        "access_with_adjusted_size": "60211acd2edc18ed76a9f2976f47b3bb9a28d1d1d339ac6e3d139274a546f304",
        "memory_region_read_accessor": "59e36c05228ed0e96bb5a64896d38071b22e32794c143753aaa0eee7766cdd75",
        "memory_region_write_accessor": "cce6e3728b9a4a14ba38fa2c1a6e57b624b8993f7939fd97b53ae0792e718167",
    },
    "hw/ia64/ia64_iosapic.c": {
        "iosapic_read": "b69f02223ed2496c8ee5269cb8e223d7d9705192c0bd0702514d9ce95f834ad6",
        "iosapic_write": "a421754d0a484ceeb07f1a0606a4a66c288e053b2689c7bed691d8c82990299a",
        "iosapic_realize": "eed7fc4e9b5a3ba5750db76570a881d785f8a10d1fb7e8fa7b7b1210e1d0906b",
    },
    "hw/ia64/hp_zx6000.c": {
        "hp_zx6000_create_pdh": "5d402c448d309ded04cee52638a5cfbd81c9b1180e2a15274323caccbfc53aae",
    },
    "hw/ia64/hp_zx6000_pdh.c": {
        "hp_zx6000_pdh_nvram_read": "4ef7c6e423666af7189921c5010ddcd4e6d359454e7af34c0ae351a6a8efd102",
        "hp_zx6000_pdh_nvram_write": "bf460995089520116c625a3eb94b4b80d4613e9ac54637370afe78e6ad4b0840",
        "hp_zx6000_pdh_realize": "ce7331d8222f86c10a6ce439e0a6d212c9c0c491ea5d1e05b895277f7360de74",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_mb": "51501112619db7f3bb98c75582e11b566307780d307257c8a725c5df64574f81",
    },
    "tcg/optimize.c": {
        "fold_mb": "e1cb2da6970fca4690cb37a79543cff014bc9e537e4df76ef169703589353d00",
        "fold_qemu_ld_1reg": "e1270d60ae6e47da459ab9264977f2d6d72b317934b52f3c1a5ecc08a3f7a2d6",
        "fold_qemu_st": "1ef96e0f21b81380ecd5a88caa9bb8b6a4dd90c8b7682cd2e917661b5c2dfe7b",
    },
}


SOURCE_ANCHORS = {
    "hw/ia64/hp_zx6000.c": (
        "#define HP_ZX6000_PDH_NVRAM_BASE UINT64_C(0x00000000feb00000)\n",
        "!hp_zx6000_create_pdh(s, errp)",
    ),
    "hw/ia64/hp_zx6000_pdh.c": (
        """static const MemoryRegionOps hp_zx6000_pdh_nvram_ops = {
            .read = hp_zx6000_pdh_nvram_read,
            .write = hp_zx6000_pdh_nvram_write,
            .endianness = DEVICE_LITTLE_ENDIAN,
            .valid = { .min_access_size = 1, .max_access_size = 8, .unaligned = true, },
            .impl = { .min_access_size = 1, .max_access_size = 8, .unaligned = true, },
        };""",
    ),
    "hw/ia64/ia64_iosapic.c": (
        "#define IOSAPIC_IOREGSEL 0x00\n",
        """static const MemoryRegionOps iosapic_ops = {
            .read = iosapic_read,
            .write = iosapic_write,
            .endianness = DEVICE_NATIVE_ENDIAN,
            .impl = { .min_access_size = 4, .max_access_size = 4, },
        };""",
    ),
    "hw/ia64/ia64_vpc.c": (
        "#define IA64_IOSAPIC_BASE 0x0000000080110000ULL\n",
        """iosapic = qdev_new(TYPE_IA64_IOSAPIC);
        if (!sysbus_realize_and_unref(SYS_BUS_DEVICE(iosapic), errp)) {
            return false;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(iosapic), 0, IA64_IOSAPIC_BASE);""",
    ),
    "include/tcg/tcg-opc.h": (
        "DEF(qemu_ld, 1, 1, 1, TCG_OPF_CALL_CLOBBER | TCG_OPF_SIDE_EFFECTS | TCG_OPF_INT)",
        "DEF(qemu_st, 0, 2, 1, TCG_OPF_CALL_CLOBBER | TCG_OPF_SIDE_EFFECTS | TCG_OPF_INT)",
    ),
    "include/hw/ia64/hp_zx6000_pdh.h": (
        "#define HP_ZX6000_PDH_NVRAM_SIZE 0x00080000U\n",
        "#define HP_ZX6000_PDH_NVRAM_COMMIT_OFFSET 0x0000fff8U\n",
    ),
    "target/ia64/cpu.h": ("#define IA64_PHYS_UC_BIT (1ULL << 63)\n",),
}


def check_paths(overrides=None):
    """Verify the source-side correspondence for the restricted trace."""
    overrides = overrides or {}

    def source(path):
        if path in overrides:
            return stripped(overrides[path])
        return stripped((ROOT / path).read_text())

    for path, expected in BODIES.items():
        text = source(path)
        for name, digest in expected.items():
            body = compact(function(text, name))
            actual = hashlib.sha256(body.encode()).hexdigest()
            require(actual == digest, f"Changed synchronous MMIO body {name}")
    for path, anchors in SOURCE_ANCHORS.items():
        text = compact(source(path))
        for anchor in anchors:
            marker = compact(anchor)
            require(text.count(marker) == 1, f"Changed selector route in {path}: {marker}")

    generator = source("target/ia64/translate/gen-system.c")
    fence_case = cases(switches(function(generator, "ia64_gen_system"))[0][2])
    require(compact(fence_case["MF_A"]) == "tcg_gen_mb(TCG_MO_ALL);break;",
            "Changed mf.a emission in the selector trace")


def number(pattern, text):
    match = re.search(pattern, compact(text))
    require(match is not None, f"Unsupported synchronous MMIO projection: {pattern}")
    return int(match[1])


def accessor_actions(source, direction):
    body = compact(function(source, f"memory_region_{direction}_accessor"))
    patterns = (
        (rf"mr->ops->{direction}\(mr->opaque,addr,(?:tmp,)?size\);", "callback"),
        (r"memory_region_shift_read_access\(value,shift,mask,tmp\);", "result"),
        (r"returnMEMTX_OK;", "success"),
    )
    actions = [(match.start(), label) for pattern, label in patterns
               for match in re.finditer(pattern, body)]
    required = {"callback", "result", "success"} if direction == "read" else {"callback", "success"}
    require(len(actions) == len(required) and {label for _, label in actions} == required,
            f"Unrecognized synchronous {direction} accessor actions")
    return "[" + ", ".join(f".{label}" for _, label in sorted(actions)) + "]"


def c_projection():
    def read(path):
        return stripped((ROOT / path).read_text())

    iosapic = read("hw/ia64/ia64_iosapic.c")
    read_register = function(iosapic, "iosapic_read")
    write_register = function(iosapic, "iosapic_write")
    require("caseIOSAPIC_IOREGSEL:result=s->reg_select;break;" in compact(read_register) and
            compact(read_register).endswith("returnresult;"), "Unrecognized selector return")
    output_bits = number(r"uint(\d+)_tresult=0;", read_register)
    input_bits = number(r"caseIOSAPIC_IOREGSEL:s->reg_select=\(uint(\d+)_t\)val;break;",
                        write_register)
    nvram = read("hw/ia64/hp_zx6000_pdh.c")
    byte_bits = number(r"uint(\d+)_tnvram_data\[HP_ZX6000_PDH_NVRAM_SIZE\];", nvram)
    load_stride = number(
        r"for\(i=0;i<size;i\+\+\)\{value\|=\(uint64_t\)s->nvram_data\[addr\+i\]<<\(i\*(\d+)\);\}",
        function(nvram, "hp_zx6000_pdh_nvram_read"),
    )
    store_stride = number(
        r"for\(i=0;i<size;i\+\+\)\{s->nvram_data\[addr\+i\]=value>>\(i\*(\d+)\);\}",
        function(nvram, "hp_zx6000_pdh_nvram_write"),
    )
    definitions = [
        "namespace IA64Acceptance.Source",
        "inductive AccessorAction where | callback | result | success deriving DecidableEq",
        f"def selectorInputBits : Nat := {input_bits}",
        f"def selectorOutputBits : Nat := {output_bits}",
        f"abbrev nvramByteBits : Nat := {byte_bits}",
        f"def nvramLoadStride : Nat := {load_stride}",
        f"def nvramStoreStride : Nat := {store_stride}",
    ]
    dispatch = read("system/memory.c")
    for direction in ("read", "write"):
        definitions.append(
            f"def {direction}Accessor : List AccessorAction := {accessor_actions(dispatch, direction)}"
        )
    return "\n".join([*definitions, "end IA64Acceptance.Source", ""])


def emit(path):
    check_paths()
    proof = (HERE / "Acceptance.lean.inc").read_text()
    path.write_text(proof.replace("namespace IA64Acceptance\n",
                                  c_projection() + "\nnamespace IA64Acceptance\n", 1))


def check():
    with tempfile.TemporaryDirectory(prefix="ia64-lean-acceptance-") as directory:
        proof = Path(directory) / "Acceptance.lean"
        emit(proof)
        subprocess.run(["lake", "env", "lean", "-DwarningAsError=true", str(proof)],
                       cwd=HERE.parent, check=True)
    print("Ordering: synchronous VPC selector and HP zx6000 PDH NVRAM acceptance checked")


def check_mutation():
    for path, function_name, original in (
        ("hw/ia64/ia64_iosapic.c", "iosapic_write", "s->reg_select = (uint32_t)val;"),
        ("hw/ia64/hp_zx6000_pdh.c", "hp_zx6000_pdh_nvram_write",
         "s->nvram_data[addr + i] = value >> (i * 8);"),
    ):
        text = (ROOT / path).read_text()
        require(text.count(original) == 1, f"Missing acceptance mutation target {function_name}")
        mutated = text.replace(original, "return;")
        try:
            check_paths({path: mutated})
        except ValueError as error:
            require(str(error) == f"Changed synchronous MMIO body {function_name}", str(error))
        else:
            raise ValueError(f"MMIO proof accepted a missing assignment in {function_name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-lean", type=Path)
    args = parser.parse_args()
    if args.emit_lean:
        emit(args.emit_lean)
    else:
        check_mutation()
        check()


if __name__ == "__main__":
    main()
