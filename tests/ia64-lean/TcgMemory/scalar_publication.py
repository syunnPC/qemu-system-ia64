# SPDX-License-Identifier: GPL-2.0-or-later
"""Source anchors for the common scalar memory operation publisher."""

import re
from pathlib import Path

from Decode.check import get_match
from Ordering.fence_emission import generate as generate_slot_control
from SlotControl.check import load
from TcgMemory.alat_load_publication import HELPERS as ALAT_HELPERS, generate as generate_alat_load
from TcgMemory.atomic_publication import generate as generate_atomic_publication
from TcgMemory.fp_fill_publication import HELPERS as FP_FILL_HELPERS, generate as generate_fp_fill
from TcgMemory.fp_load_publication import HELPERS as FP_LOAD_HELPERS, generate as generate_fp_load
from TcgMemory.fp_pair_publication import generate as generate_fp_pair
from TcgMemory.fp_store_publication import HELPERS as FP_STORE_HELPERS, generate as generate_fp_store
from TcgMemory.memory_hint_publication import HELPERS as HINT_HELPERS, generate as generate_memory_hints
from TcgMemory.translation_query_publication import (
    HELPERS as QUERY_HELPERS, generate as generate_translation_queries,
)
from TcgMemory.spec_load_publication import HELPERS as SPEC_HELPERS, generate as generate_spec_load
from TcgMemory.spill_fill_publication import generate as generate_spill_fill
from TcgMemory.wide_memory_publication import HELPERS as WIDE_HELPERS, generate as generate_wide_memory
from SlotControl.generic_tail import generate as generate_generic_tail
from SlotControl.reify import fixed


BODIES = {
    "tcg/tcg-op-ldst.c": {
        "tcg_canonicalize_memop": "151686b07c0501096575577acdc309b65cb32c390cdc4ebefb0f52346388d3ee",
        "gen_ldst1": "1a168f677ca0cbb8ea41fb5d0b4a2b75e56fba64eb33fb4a07c0abacd4119b06",
        "gen_ld_i64": "b30f4467497e6717558275f61268afdb31e439db7e0ef02a6bfc9b45fa131596",
        "gen_st_i64": "e815d294043da800e3e6de320b340f7ee3b58c123ed986e5607fcb7b92a2f8a3",
        "tcg_gen_req_mo": "664ff0b0612cd403e3291a3610024bfce67533d613ce681e0b7d5fd8b9084745",
        "tci_extend_addr": "49ec612a4cd2bb39db8fb463fd0b17983cfda31ea2b92065aeaaad9ff97e0b6b",
        "plugin_maybe_preserve_addr": "23650d8b63a19fd2118a50144405ac43d039ed9aa3e03f039bd4ff98d829dfc1",
        "plugin_gen_mem_callbacks": "c407966e378394e93697ee1f25d46f5480075cead62dd1ba6b37433adac448f8",
        "plugin_gen_mem_callbacks_i64": "6b22597e23e17aa8f34d77fb896004187508123f28a6143d110e6593748007f7",
        "tcg_gen_qemu_ld_i64_int": "3b59e165c4a834a9b403d032ad5eb0044032fd0382eb2fdf17dc9e5c8cd0a08d",
        "tcg_gen_qemu_st_i64_int": "8d3334caef0dd7549819067a261c7f72285af6a90df19d255e653c4b5dac77fe",
        "tcg_gen_qemu_ld_i64_chk": "0cea9d41dda9f9f4e9731ea0af42c8e1cb2c9bde3258f9412f4c4fb521d3efb0",
        "tcg_gen_qemu_st_i64_chk": "516dde71165f0f6c4bde4b04cb60a9c4b9f5e0056560d6c6afdc565ec7ee8868",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_bswap16_i64": "710a7e08116656ffc6ca50a6da6d93f027282bc27ecdecc6e59799769e327ce7",
        "tcg_gen_bswap32_i64": "0591614d8cf204895c1ff829c66febf5ac5ed9d54586a64e2a0c680187fd59ce",
        "tcg_gen_bswap64_i64": "3b0809998a40f6823c7f7134ee8e8823b28242c33761740960768152088f6ef7",
        "tcg_gen_ext8u_i64": "53105a2be414ef68ab9a57e5b57d547d3b40211c72d034cd399288ddaf011ca9",
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
        "tcg_gen_shli_i64": "3bd6729e8ab872b3a256d4e6c7e76d539ca69e8d0b8236cbad593b90c58b906f",
        "tcg_gen_shri_i64": "183bd64646682ceb96ed1e4fdb30049bedc77154e35a54a39a7235b8728711e4",
        "tcg_gen_mb": "51501112619db7f3bb98c75582e11b566307780d307257c8a725c5df64574f81",
        "tcg_gen_plugin_mem_cb": "fbdf5a40c304b145421229f61937b4d2e7913ecb499cbed9eafc12caf2433e7a",
        "tcg_gen_st_i64": "faaff49b6378d2fc7f369c32414cf704e5c1fae8cc343a2de3e37cff37fd8c0b",
        "tcg_gen_mov_i64": "4e1f97f6a105fbe2fb73f2ebac8d6489dcac5c67906a4addd7cba9ed67a55810",
        "tcg_gen_op3i_i64": "6463acc6803ab0ccca3f78069f9d6e04b6a3cae17e89656c4a19434b8a39f54f",
    },
    "include/exec/memop.h": {
        "memop_tlb_alignment_bits": "d1214ee1e31caca5d543d287d7260abb4e42c5bdd2a152b00561eb674da357e9",
        "memop_alignment_bits": "274fcdbdc953de7ac3ee8154f7915bac94cb124065e821ea3ea0c2164dd7ecce",
    },
    "include/exec/memopidx.h": {
        "make_memop_idx": "eae273c91e750f62d5e0c67cf67ecbaa43dabe4002ba00b4612096e58c50e94d",
    },
    "include/qemu/plugin.h": {
        "make_plugin_meminfo": "d0621d6d4ef432d17901be9b75ba8fdcf0783ceca1de5c4e5bdfb12af81a619f",
    },
    "target/ia64/translate/translate.c": {
        "ia64_memop_with_endian": "eafa7173ada8890d658ab7a992db9a2284e23590a2cfd72ec38ee2cd518a3530",
        "ia64_data_memop": "92def76937a1c6c46948daee9b0a129843866e98c60e186424ac044d04e917dd",
    },
}


def generate(root):
    for path, functions in BODIES.items():
        source = load(root, path)
        for name, digest in functions.items():
            fixed(source, name, digest)

    layouts = load(root, "include/exec/memop.h")
    for name, value in (("MO_8", "0"), ("MO_16", "1"), ("MO_32", "2"), ("MO_64", "3"),
                        ("MO_BSWAP", "0x10"), ("MO_ASHIFT", "5"), ("MO_ATOM_SHIFT", "9"),
                        ("MO_ALIGN", "MO_AMASK"), ("MO_UNALN", "0"),
                        ("MO_AMASK", "0x7 << MO_ASHIFT"), ("MO_ATOM_NONE", "5 << MO_ATOM_SHIFT"),
                        ("MO_ATOM_MASK", "7 << MO_ATOM_SHIFT")):
        get_match(rf"^\s*{name}\s*=\s*{re.escape(value)},", layouts, f"scalar layout {name}")
    barriers = load(root, "include/tcg/tcg-mo.h")
    for name, value in (("LD_LD", "01"), ("ST_LD", "02"), ("LD_ST", "04"), ("ST_ST", "08"),
                        ("ALL", "0F"), ("BAR_SC", "30")):
        macro = f"TCG_{name}" if name == "BAR_SC" else f"TCG_MO_{name}"
        get_match(rf"^\s*{macro}\s*=\s*0x{value},", barriers, f"memory-order mask {macro}")
    cpu = load(root, "target/ia64/cpu.c")
    get_match(r"\.guest_default_memory_order\s*=\s*TCG_MO_ALL & ~TCG_MO_ST_LD,",
              cpu, "IA-64 default generic TCG memory-order mask")
    plugin = load(root, "include/plugins/qemu-plugin.h")
    get_match(r"enum qemu_plugin_mem_rw \{\s*QEMU_PLUGIN_MEM_R = 1,\s*QEMU_PLUGIN_MEM_W,",
              plugin, "read and write plugin codes")
    header = load(root, "include/tcg/tcg.h")
    get_match(r"TCG_BSWAP_IZ = 1,\s*TCG_BSWAP_OZ = 2,", header, "zero-representation swap flags")
    opcodes = load(root, "include/tcg/tcg-opc.h")
    for opcode, arity in (("qemu_ld", "1, 1, 1"), ("qemu_st", "0, 2, 1"),
                          ("plugin_mem_cb", "0, 1, 1")):
        get_match(rf"^DEF\({opcode}, {arity},", opcodes, f"{opcode} operation arity")
    return Path(__file__).with_name("ScalarPublication.lean.inc").read_text(encoding="utf-8")


NATIVE_BODIES = {
    "target/ia64/translate/translate.c": {
        "ia64_gen_merced_dtlb1_touch": "008704ae79654e1ecaccbe489f6231e05ead08d124681db1ddc839586a6eb8f9",
        "ia64_gen_alat_write_begin": "aea93dd20340dd370e06f83182eb2b9a5256ddb6a9ac26cab6e5f2c683d82451",
        "ia64_gen_alat_write_end": "f2b336f44bc50da13976c541be9a5288bcefb3d90569a7a4b82c2009c755f91b",
        "ia64_gen_qemu_ld_i64": "bd29177bd7f655bc3c2675897601b888669dcff69b03c513996d6e688cc2c1a7",
        "ia64_gen_qemu_st_i64": "f56cf58368d263a9a8a2dfbb091b44587eb332b501447195889c0b8e1dba0c9a",
        "ia64_gen_memory_acquire": "dd21e21fa6326782ab499cb23d88e7345191d536db2f4a3320ec03ce6ac51bdd",
        "ia64_gen_memory_release": "2e2d611544395962fe4d9d3238fe24c45218a11715545115df495382006f79f5",
        "ia64_tr_init_disas_context": "11c36accd09726ea291b21b14bb28b5aaa026439508a4f5aeec8e472065eb5f3",
    },
    "target/ia64/translate/gen-memory.c": {
        "ia64_gen_memory": "0f53143aeb77a606a81b4c22bf1a23e7f886cc390a5a8a5010a23372f7b2ff42",
        "ia64_gen_integer_load": "9ba4e2405148f55972fc6d8ba52b8fe8ea1330c497b83fa676f87bc5eae27d5f",
        "ia64_memory_plan": "38173a3fca6e065f65e52d53647c83df8c58f1ab7e4aada4ddb5cd050f467816",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_muli_i64": "09df18d47ad628244b49ebfa7b78e65473c0f6a218d35d710750ed8bff7d40d5",
        "tcg_gen_addi_i64": "2c11242e53180bb106a8016d3ff04091637cb970c497b4c551635655b0d10f37",
        "tcg_gen_subi_i64": "de0cfd87d31325ecc7c1d7744823aeccc5bedf649ce06df0a3a5983c5b362a48",
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_ld8u_i64": "5152e88b8e3ebd6a6ee8bf455457f7e76ef41c07e06c7d1464b3694b9cb63e9f",
        "tcg_gen_ld32u_i64": "ccd94ee885e56fd8763b45dee530ce35f0558c399c8c991251d6741433f41b33",
        "tcg_gen_ld_i64": "3e0c83aeaeed86d0fdd8e59159495a8e4792975e0d2e9a47d2576ff8f4fab5d1",
        "tcg_gen_add_i64": "ed66ba29c6e2c5fd54351c37214b289376036272e5092f85581cb190eb7ae482",
        "tcg_gen_and_i64": "97dda414a58c6828727c3a8d714aa399712a229c57f6aae3afa098f992e3a6de",
        "tcg_gen_xor_i64": "66e6c5018c669824634b64fc829509a4a705b28d8741f07745e86d6275829348",
        "tcg_gen_brcond_i64": "f63f852171720bd13cf1d331896eeb376bc702d899ad4422fabe081d6423ea2b",
        "tcg_gen_brcondi_i64": "ec91dc180db5825de39980783b3b8bd04b0e3212778cef80f8c9351e2136c866",
        "gen_set_label": "c1c24d980e4c7159ccf04c8bebf6b0008a0e7076ea9563d0ed5667f0037eebff",
    },
    "include/tcg/tcg-op-common.h": {
        "tcg_gen_add_ptr": "eeaa9c472a180ea7b4b833d75fdc3603c82fa292ad696715881b0c2fac38dca4",
        "tcg_gen_trunc_i64_ptr": "e15b4196e5081bca66893e9f237090163ff651d84982a8d2ecd09bd650a69c6b",
    },
}


def generate_native(root, *, scalar_source=None):
    for path, functions in NATIVE_BODIES.items():
        source = load(root, path)
        for name, digest in functions.items():
            fixed(source, name, digest)
    mmu = load(root, "target/ia64/cpu.h")
    for name, value in (("IA64_DTLB1_MAX", 32), ("IA64_DTLB1_LOOKUP_PAGE_SHIFT", 12),
                        ("IA64_REGION_SHIFT", 61), ("IA64_RR_RID_SHIFT", 8)):
        get_match(rf"^#define {name}\s+{value}\s*$", mmu, f"Merced probe constant {name}")
    helper_names = ("alat_write_begin", "alat_write_end", "merced_dtlb1_touch")
    if scalar_source is not None:
        check_load(root)
        helper_names += ("data_debug", "check_alignment", "cmp8xchg16", "read_ar", "st_spill_unat", *ALAT_HELPERS, *SPEC_HELPERS, *FP_STORE_HELPERS, *FP_FILL_HELPERS, *FP_LOAD_HELPERS, *WIDE_HELPERS, *HINT_HELPERS, *QUERY_HELPERS)
    here = Path(__file__).parent
    modules = [
        "",
        generate_generic_tail(root, extra_helpers=helper_names),
        (here / "ScalarPublicationEncoded.lean.inc").read_text(encoding="utf-8"),
        (here / "ScalarPublicationNative.lean.inc").read_text(encoding="utf-8"),
        generate_atomic_publication(root),
    ]
    if scalar_source is not None:
        mask = get_match(r"^def programFenceMask : BitVec 8 := (\d+)$",
                         scalar_source, "shared fence mask")[1]
        modules += [
            "namespace TraceOrder.Lowering\ndef fence : BitVec 8 := " + mask +
            "\nend TraceOrder.Lowering",
            generate_slot_control(root, include_decoder=False, include_helper_tail=False),
            (here / "ScalarLoadSlot.lean.inc").read_text(encoding="utf-8"),
            (here / "ScalarStoreSlot.lean.inc").read_text(encoding="utf-8"),
            (here / "AtomicSlot.lean.inc").read_text(encoding="utf-8"),
            (here / "WideCompareSlot.lean.inc").read_text(encoding="utf-8"),
            generate_alat_load(root),
            generate_spec_load(root),
            generate_spill_fill(root),
            generate_fp_store(root),
            generate_fp_fill(root),
            generate_wide_memory(root),
            generate_fp_load(root),
            generate_fp_pair(root),
            generate_memory_hints(root),
            generate_translation_queries(root),
        ]
    return "\n".join(modules)


LOAD_BODIES = {
    "target/ia64/translate/gen-branch.c": {"ia64_gen_branch": "0d3111fa3785245f1d17f80be8a80421f6955cec30863b9b6b61fa38341ff45b"},
    "target/ia64/translate/translate.c": {
        "ia64_analyze_self_counted_loop": "19f85170ddbb2cb196909d4c049af609e8bc34ae4cd8c76991f03f6bdef4535e",
        "ia64_is_fill_st1_postinc": "e30485a68f768bb05066970095625466d219d8d828b0761f15c06d9d1bf6d43a",
        "ia64_insn_is_empty_hint": "0281e83828b3593d20de4957132bb2941f25479da3a7f121af9bfeee212e6838",
        "ia64_insn_has_illegal_register": "4efa09e06e7b784d8284540fc5dd9e18bfb7d05e31ae289f3d8cd7e220223449",
        "ia64_insn_has_reserved_mask_field": "f5ac762856557dedc8a216db747d9e76ba97e2fe68e499374af09731c1cb297e",
        "ia64_insn_psr_ic_must_be_clear": "79b33c238d4dc58bd8111efe4323a95a1aaf7383249625833c1dc9017a01309d",
        "ia64_insn_needs_16byte_atomics": "423c5dd7cd14046830cd6858252cb66d54b97f64f4da4d1e7762a99af9277303",
        "ia64_nat_known": "8f49c86bb608b848edb1db827fced9ce54130df7e9f9bb9b63d482ff6d49f908",
        "ia64_gen_prepare_insn": "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703",
        "ia64_gen_insn": "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d",
        "ia64_gen_check_alignment": "5c3ebc02302d3cbde9788f4549b57563cf958d2fe92f92cbd421e2491b3dfa0d",
        "ia64_gen_check_alignment_model": "94e068ff98052d65db1e3f2dc30d4eb9979c17f33b6a7af7bf5ea9f150edb280",
        "ia64_gen_check_alignment_only": "02cc4f9098f349b35a90b34955398780814e0496cba9a97d8948e609913f9a9f",
        "ia64_gen_check_data_debug": "d023b129a46f12ae558595c75c4f9b4e0efd065454f082c9eff0de21df4c5895",
        "ia64_gen_sync_ip_for_helper": "53bba071d1c1f6103ecf7502ee33607ff02607d2f71c3dd7fefb2f936be5b948",
        "ia64_gen_check_nat_consumption": "38757c4729da981b7c099a0fce084307b271fe00ef1ee14c53bb604dbdb49346",
        "ia64_gen_gr_nat_clear": "88d9a97e1c3bebefc21a1b185102f57e5f7376b32ee9959f7cb41ec249c7158f",
        "ia64_gen_gr_nat_read": "a4147dc7899d6eb6b21907930c617c4aa6cfe15418d6a2f0d45eaf918b97023c",
        "ia64_gen_note_stacked_gr_write": "0f6d9ad83a04614eff929c5223b1d63831fc23ac1bebecc3a9e2f1ea010906cb",
        "ia64_gen_gr_nat_assign_masked": "0fd43dcbef5631a3f1b50a9af5f398477537ed3fe1e888cb1b4088f55a8b8025",
        "ia64_gen_gr_nat_assign": "110470c6a770ea67a4a3251735df184bd43eb4a9b29cb95c2815aa50e863bc4d",
        "ia64_gen_check_gr_in_frame": "4b9ca805eec9cdc795b6bad464a631a2df1fe0d1dbb570268fb29b134db04485",
        "ia64_load_base_update_has_same_target": "5350f53841cc9db7275023cd9a6e8369b79a6acddef1b4991cd3027cbddc2402",
        "ia64_current_insn_definitely_executes": "1d0c49b122179189f145002ccd7ae60748ab7b72baa8e0bc1a3bc8874175c6e6",
        "ia64_gen_set_fault_slot": "0e7e53185772c27a8081b79722eb19a589a275fc076b9c9b7087c7018dca0cc0",
        "ia64_gr_src": "0367b74cf8a2173c363c30ab1647ddfef6968ea4426865f6b0df6dd5258e3b53",
    },
    "target/ia64/translate/gen-memory.c": {
        "ia64_gen_check_nat_access": "a71b30daeec2dc198883817407a62f81be36a01eee1e3f7367907c7cbd9739d4",
        "ia64_gen_load_reg_base_update": "4f5a2f7f0dd2c9a9ec61b4e417f1e4b2c5f5b6fdf168fc296400cf2e824c5fb3",
        "ia64_gen_load_reg_base_update_inputs": "885eedf7a3609c11fe7d3c00c876de2eb2b46e141f940d39d2ddc5213ace61cb",
        "ia64_gen_memory_plan_base_update": "4097101b77d5f001f79fba9b2e8957d2de717046a55fe0109687e38fa0316a72",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_ld8u_i32": "0cb01ef5246a31fcb83d2d7c467e01f1dc47b731e232793a8703b26256ae9881",
        "tcg_gen_brcond_i32": "a237c8b5baf238ae1a881231ef4ead3377c7835b2b7b6969b36ada1255729fab",
        "tcg_gen_brcondi_i32": "297f55d0ccb1d80e7221828feaaabf7fed0d4f9522307dec858b21757e0b8dc7",
        "tcg_gen_movcond_i64": "d0d5d42e11f6606b65e31c7f927cc2e2cbd339e904faf4b982cfa69ba485e1b4",
        "tcg_gen_op6i_i64": "721f2cf7f04182ac4960e0639339d53e9f0a76da072da19dcfc9b4ab63b60046",
        "tcg_gen_ori_i64": "6b8ffe10b5993200f000f1e7369102b18fe206f2513d19f37724a8a68cb7d1fb",
        "tcg_gen_or_i64": "b3984987f50bc79ad6aa01d3c49b3e39b89c52de3535bf3a65e4bfb91ce71d81",
        "tcg_gen_st_i32": "12c7505e473a02cff1afc4e8159de7b8f740d136c926a248a2674682f1849e52",
    },
}


def check_load(root):
    for path, functions in LOAD_BODIES.items():
        source = load(root, path)
        for name, digest in functions.items():
            fixed(source, name, digest)
    branch = load(root, "target/ia64/translate/gen-branch.c")
    get_match(r"if \(ia64_gen_fill_st1_cloop\(ctx, insn, target, l_nobr, record_iipa,",
              branch, "fused byte fill is published by the counted branch")
    cpu = load(root, "target/ia64/cpu.h")
    for name, pattern in (
        ("IA64_ALIGNMENT_NATURAL_SHIFT", r"8"),
        ("IA64_ALIGNMENT_CLASS_SHIFT", r"16"),
        ("IA64_ALIGNMENT_DATUM_MASK", r"0xffU"),
        ("IA64_STACKED_GR_BASE", r"32"),
        ("IA64_PSR_DB", r"\(1ULL << 24\)"),
        ("IA64_ISR_R", r"\(1ULL << 34\)"),
        ("IA64_ISR_W", r"\(1ULL << 33\)"),
    ):
        get_match(rf"^#define {name}\s+{pattern}\s*$", cpu, f"typed load constant {name}")
    get_match(r"IA64_ALIGNMENT_GENERIC,\s*IA64_ALIGNMENT_INTEGER,", cpu, "integer alignment class")
    get_match(r"IA64_EXCP_ILLEGAL\s*=\s*2,", cpu, "illegal operation helper code")
    get_match(
        r"#define IA64_ALIGNMENT_INFO\(datum, natural, cls\)\s*\\\s*"
        r"\(\(\(uint32_t\)\(datum\) & IA64_ALIGNMENT_DATUM_MASK\) \|\s*\\\s*"
        r"\(\(\(uint32_t\)\(natural\) & 0xffU\) << IA64_ALIGNMENT_NATURAL_SHIFT\) \|\s*\\\s*"
        r"\(\(\(uint32_t\)\(cls\) & 0xffU\) << IA64_ALIGNMENT_CLASS_SHIFT\)\)",
        cpu,
        "typed alignment helper bitfields",
    )
