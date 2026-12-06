# SPDX-License-Identifier: GPL-2.0-or-later
"""Check source entry points for generic ordering and local forwarding."""

from hashlib import sha256
from pathlib import Path
import re

from Ordering.check import compact, function, read, require

HERE = Path(__file__).resolve().parent


def generate():
    checked = {
        "target/ia64/translate/translate.c": {
            "ia64_memop_with_endian": "eafa7173ada8890d658ab7a992db9a2284e23590a2cfd72ec38ee2cd518a3530",
            "ia64_data_memop": "92def76937a1c6c46948daee9b0a129843866e98c60e186424ac044d04e917dd",
        },
        "include/exec/memopidx.h": {
            "make_memop_idx": "eae273c91e750f62d5e0c67cf67ecbaa43dabe4002ba00b4612096e58c50e94d",
            "get_memop": "f0d1f219b7bf47fb208c836839ed343a1dbabcf023e37c00f47b14e2e17e6e8c",
            "get_mmuidx": "bbeb11869693881a0c245cedc616917bb8e4cd780ab1381ecd79c9682b4b3c1c",
        },
        "target/ia64/exec-access.c": {
            "ia64_exec_load_data": "1883ccc0e98cb2926120ed43395ea06f83a84a07b668053b51d534ce672cd095",
        },
        "accel/tcg/cputlb.c": {
            "do_ld1_mmu": "59b297eed665c0dd4bb7320a5d33f00238eed02ea85410cad5b500173243cb2d",
            "do_ld2_mmu": "35e57ae9003702ada17d129c56cecba925948e648d24c87816e6eb68ab7872cc",
            "do_ld4_mmu": "3908ffcb8e22c23640aee1aee682eff2194af2e9cfda1538f524ee3c864147f2",
            "do_ld8_mmu": "81f431f6d69bad50df868bfb53f625ebfebe179bed51ef5858491f77be380562",
        },
    }
    for name, functions in checked.items():
        source = read(name)
        for symbol, expected in functions.items():
            actual = sha256(compact(function(source, symbol)).encode()).hexdigest()
            require(actual == expected, f"changed generic ordering source in {symbol}")
    memop = read("include/exec/memop.h")
    for name, number in (("MO_8", "0"), ("MO_SIZE", "0x07"), ("MO_BSWAP", "0x10")):
        require(re.search(rf"\b{name}\s*=\s*{number},", memop) is not None,
                f"changed MemOp field {name}")
    require(re.search(
        r"#if HOST_BIG_ENDIAN\s+MO_LE\s*=\s*MO_BSWAP,\s+MO_BE\s*=\s*0,\s+"
        r"#else\s+MO_LE\s*=\s*0,\s+MO_BE\s*=\s*MO_BSWAP,\s+#endif", memop
    ) is not None, "changed compile-time mapping for data endian")
    runtime = compact(read("accel/tcg/backend-ldst.h"))
    require("((type)&guest_mo&~TCG_TARGET_DEFAULT_MO)" in runtime and
            "tcg_req_mo(cpu->cc->tcg_ops->guest_default_memory_order,type)" in runtime,
            "changed generic helper memory-order filtering")
    return "\n".join((HERE / path).read_text(encoding="utf-8")
                     for path in ("GenericBarrier.lean.inc", "GenericBypass.lean.inc"))
