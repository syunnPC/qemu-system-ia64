# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind IA-64 LD16/ST16 to 64-bit-address system TCG publication."""

from pathlib import Path

from Decode.check import get_match
from Integer.check import cases, compact, function, require, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed
from TcgMemory.primitive import check_body


OPCODES = ("LD16", "ST16")
HELPERS = ("check_montecito_16byte_access", "write_ar")
BODY_PINS = {
    "target/ia64/translate/translate.c": {
        "ia64_gen_qemu_ld_i128": "ee65db91b765f67c34b49c2af3631dde7425f95600a3a7c133b70212ae9a6301",
        "ia64_gen_qemu_st_i128": "3a7a1b1d4db4c71633946aeb3527d42c48b30bc3765fb2401a44cba355d7ba50",
    },
    "tcg/tcg-op-ldst.c": {
        "tcg_gen_qemu_ld_i128_int": "3e9eba07291a8dd66cd203266f7aae2c36ca08308d6a6aaeec94c3c7b84d19ec",
        "tcg_gen_qemu_st_i128_int": "8e4521d91a848c888f513cadbff5117dfebf3f8c2ed4bdad671f3cbc05dee020",
        "use_two_i64_for_i128": "d13c5cc502b0a836da1389618efae2af001dbff933167baf5f0a55927432d552",
        "plugin_gen_mem_callbacks_i128": "c9d401f584f654373a1663817dec46137146d0b3b38b98e88cd41316209a53bc",
        "gen_ldst2": "a660c5b5dde494a7f07fb32121388eee4a361a4c3ceae595854172781ec388ad",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_concat_i64_i128": "f2d8138d9977181bde788bb112c650f494031951fa38278f3fd772d37b11f5fc",
        "tcg_gen_extr_i128_i64": "757613e6bc8a44bd70b5998ef5437cfa41bc03f3125ba1e78643841f8665bb79",
    },
    "tcg/tcg.c": {
        "layout_arg_normal_n": "08aa2a720ee0a6c7128f368c274c655510829743b8da5bc5b6b0d44b2506ad57",
        "layout_arg_by_ref": "3033ccbe943308c20b285ff79f0d619643058cd3f72503f5a68d6470dd975fa2",
    },
}
DISPATCH = {
    "LD16": "4b5b854942ab760b6591725bafcb095b1e449b006723e14339841b4a53c350b1",
    "ST16": "2422f2b7d4023ac8b54a03bccda56e566c07e6455a1d06efa0aade07f760c6aa",
}


def generate(root):
    config = load(root, "configs/targets/ia64-softmmu.mak")
    get_match(r"^TARGET_ARCH=ia64$", config, "IA-64 system target")
    get_match(r"^TARGET_LONG_BITS=64$", config, "IA-64 address width")
    require(not (root / "configs/targets/ia64-linux-user.mak").exists(),
            "IA-64 user-mode target needs a separate i128 projection")
    get_match(r"^#ifdef CONFIG_USER_ONLY\n#define tcg_use_softmmu false\n#else\n"
              r"#define tcg_use_softmmu true\n#endif", load(root, "tcg/tcg-internal.h"),
              "system TCG always rejects paired i64 fallback")
    for path, bodies in BODY_PINS.items():
        text = load(root, path)
        for name, digest in bodies.items():
            fixed(text, name, digest)
    source = load(root, "target/ia64/translate/gen-memory.c")
    dispatch = cases(switches(function(stripped(source), "ia64_gen_memory"))[0][2])
    for opcode, digest in DISPATCH.items():
        check_body(compact(dispatch[opcode]), digest, opcode)
    helpers = load(root, "accel/tcg/tcg-runtime.h")
    get_match(r"^DEF_HELPER_FLAGS_3\(ld_i128, TCG_CALL_NO_WG, i128, env, i64, i32\)$",
              helpers, "system i128 load helper signature")
    get_match(r"^DEF_HELPER_FLAGS_4\(st_i128, TCG_CALL_NO_WG, void, env, i64, i128, i32\)$",
              helpers, "system i128 store helper signature")
    here = Path(__file__).parent
    return "\n".join((here / name).read_text(encoding="utf-8") for name in
                     ("WideNative.lean.inc", "WideLoadStoreSlot.lean.inc"))
