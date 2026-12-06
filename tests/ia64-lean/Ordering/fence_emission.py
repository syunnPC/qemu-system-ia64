# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind native M24 memory, synchronization and serialization TCG emission."""

from pathlib import Path
import re

from Decode.check import get_match
from Integer.check import require
from SlotControl import add, alu, bundle, check, generic_tail
from SlotControl.reify import fixed

HERE = Path(__file__).resolve().parent
FORMS = ("MF", "MF_A", "SRLZ", "SRLZ_D", "SYNC_I", "FWB")
TRANSLATOR = "target/ia64/translate/translate.c"
TRANSLATOR_SLICE = {
    "ia64_gen_exit_to_slot_completed": "54f776cf304e39d6b255b1f99016b816bc989f1653436be1e91b39b3c4c335b8",
    "ia64_gen_exit_to_slot": "c92f3082d61faa75d1686b3f352b9fdd04a50a03d91110faaa54b15dcbda24b9",
    "ia64_gen_exit_to": "ec828681d37fcc346656d4f0de1efc653b3faa9524d14da91726bc6ecc73778d",
    "ia64_gen_save_fault_slot_from_ri": "0a05d199b181a8e53cbcfb42b6290f0b76bcf338b7b5df764805ff8406663367",
    "ia64_gen_set_ri": "b2bfb1878d65f29a476713bb63721d3c76c030c560eac87d07c52fdeeb7a3c50",
    "ia64_decode_insn_for_model": "f2907b38c98affd6743f81327b487e5aace781b845e6b57d85d55c921d5986a8",
    "ia64_insn_is_privileged": "38dc979633c187b6b6410a89988bb76e18ee51bdafecfb983a6c27ee901a39cd",
    "ia64_prepare_self_counted_loop": "7edbe09aa728a0627867c677ec2aecb4ce66041d48d023d920ea129a82f4bf76",
    "ia64_gen_set_fault_slot": "0e7e53185772c27a8081b79722eb19a589a275fc076b9c9b7087c7018dca0cc0",
    "ia64_insn_may_modify_psr_ri": "82d0fd9eeb8916728540acda46aae41af5e22dab656d9d973af56d66afd4cc1a",
    "ia64_update_cached_register_state": "b2e1c0f00c5db6ae32e840649e327a5990787555ebd31f3cbdd625fb8ba2bc9a",
    "ia64_update_nat_known": "918ae2cec105993f15c837a12cd3d5f6cfc8227e0a0f318df8d4c53c5d021266",
    "ia64_insn_is_empty_hint": "0281e83828b3593d20de4957132bb2941f25479da3a7f121af9bfeee212e6838",
    "ia64_insn_may_set_fault_suppression": "4c427f0aa5b536ea7022ae0d8c6e77174ca86c46e3a4a954078462ae8ecf05d7",
    "ia64_tr_translate_insn": "20bcdf87f0506b2138d5b738068091c1edb0625ebab566ba3c0c32dd5380cc38",
    "ia64_tr_tb_stop": "aed42659ddf17fcf739e5df9b2ee6165dcc12eac80da0df91126c8c45eee4a4e",
    "ia64_gen_goto_tb": "5df7bd1542e1adb9b681372152247de25a362731b7696bfe2b26d5ef2220c1e9",
    "ia64_gen_goto_tb_group": "c5f02d9adf59a9366f9c908fc61e58339673fb74aa6c53d9ec92e1fbe328042c",
    "ia64_gen_lookup_or_exit": "5fd471065742e54f8141895323e6b68c5f44b91f5db501f90af7d00450b973a4",
    "ia64_gen_save_fault_slot_for_exit": "3c848fdca3220a266132726b31f86115516d60486b024f7cdaea175c9a341a73",
    "ia64_gen_insn": "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d",
    "ia64_gen_prepare_insn": "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703",
    "ia64_insn_generator": "647af414fdea11fd4290cf0aafe3264da1bc524c1be77de5f382127727e11aa6",
    "ia64_gen_dispatch": "3bc4394b720eecbf04ab698867bd569d144c6b7f4d41adce9a1d07e495e2755b",
    "ia64_gen_predicate_skip": "f17f0df28fe8edd2c381bb5ad09919c16dadc0b2600bd6c43e111456597aa890",
    "ia64_gen_predicate_end": "8a56c902008952a0a4f85b63798184dc69f2456295c8843a29cc842b7bdcb73f",
    "ia64_predicate_known": "9df0ecddb5214a7a463839972a3cb5ffe987ad8cfca97b13dd5f7d9cc9e10a03",
    "ia64_current_insn_cannot_execute": "09b44e5eadf833e37ffc76200524db71dbb76526cda3de862e7b3a8a4c6966e7",
    "ia64_predicate_nullifies_insn": "1daeba7f84778ca59f7d61d05a96ee6d4c5df4ff8df33746e2c46ac49e8b6faa",
    "ia64_gen_predicated_integer": "53f09bc44584f64be7304ead42ece8982c0fe9a4f5413c659fcbd2fcd9d432d7",
    "ia64_insn_required_integer_feature": "fb503583563814860d372f87a8a937ee3b6266c2b5f51884b642ca30f5fc7965",
    "ia64_insn_fp_read_sets": "32fdfb44f4ba8b3e9ddac789eab820ea2c294399bf33aedb94381f3e82e4ef75",
    "ia64_insn_fp_write_sets": "8d22cfe1fd2a2b2d2d0221de8d36a7c408d8fb0c92b1b1692e7b19333fa17506",
    "ia64_insn_writes_gr_r1": "bd78788433b765d5d182dd911fff0cc99054f8a553dff2f8ee7eb8ef0622003a",
    "ia64_compare_has_equal_targets": "2b32a72af4bc2466047ac4ef6969a0fff9c47275e7b2ce5772a6d6e82d230cfb",
    "ia64_load_base_update_has_same_target": "5350f53841cc9db7275023cd9a6e8369b79a6acddef1b4991cd3027cbddc2402",
}
GENERIC_OPERATIONS = {
    "target/ia64/decode/decode.c": {"ia64_apply_mlx_long_fixup": "3bd265016eb14a06cc29275f57850853da931433fa7b7516b16bc28a77e9af80"},
    "accel/tcg/translator.c": {
        "translator_use_goto_tb": "27a6e09af4ab45b14f305b3a98ca1cf21243d27f4acdf5bb0cc7beaa52c0e0af",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_extrl_i64_i32": "4a960f914f7cd09d577bdae85973d7f4409bfaf1c4d847d25c2b84523841b520",
        "tcg_gen_shli_i64": "3bd6729e8ab872b3a256d4e6c7e76d539ca69e8d0b8236cbad593b90c58b906f",
        "tcg_gen_shri_i64": "183bd64646682ceb96ed1e4fdb30049bedc77154e35a54a39a7235b8728711e4",
        "tcg_gen_shl_i64": "e8b5e2fb191a31ccd5a6f4c89ebdb219908babe006029fc62893e805ceee84c6",
        "tcg_gen_shr_i64": "8c03d392fc9bdfc6928a97259ae7935b26503d7f05bfa02708afc3e7cb6ef806",
        "gen_set_label": "c1c24d980e4c7159ccf04c8bebf6b0008a0e7076ea9563d0ed5667f0037eebff",
        "tcg_gen_mb": "51501112619db7f3bb98c75582e11b566307780d307257c8a725c5df64574f81",
        "tcg_gen_op1": "2d6877d0b76efc94d144d404c9de5513288e37155c7c8403511b0a2e081751b7",
        "tcg_gen_op4ii_i64": "671e4b5497166ab4113e6715863820e4675e4503e7ad1bc139772d64c14f258c",
        "tcg_gen_brcondi_i64": "ec91dc180db5825de39980783b3b8bd04b0e3212778cef80f8c9351e2136c866",
        "tcg_gen_brcond_i64": "f63f852171720bd13cf1d331896eeb376bc702d899ad4422fabe081d6423ea2b",
    },
    "tcg/tcg.c": {
        "gen_new_label": "72b7e7c07ffc9902ea8d7e1beea4f71528343582a09aa9bf878f5a0aaa8f977e",
        "tcg_constant_internal": "3e517a18bbe38ab6206181b56bee24a6bd7a62b4666f945489f39177f48d9940",
        "tcg_constant_i64": "1128efa723fa1a7ce1698ef4aa2249e512ebb6f7f108981114876f96797b8003",
        "tcg_emit_op": "85f20998da80ebd3ec6e95c5334c347f387c7ce08894056291d55b1394579481",
        "tcg_op_alloc": "be2373b6bcd557268ecb0f80b52ae2ac69286174e00fbce5926663261a181e0e",
    },
}


def verify_paths(root):
    system = check.load(root, "target/ia64/translate/gen-system.c")
    translator = check.load(root, TRANSLATOR)
    get_match(
        r"for \(i = 0; i < IA64_PR_COUNT; \+\+i\) \{\s*"
        r"cpu_pr\[i\] = tcg_global_mem_new_i64\(\s*"
        r"tcg_env, offsetof\(CPUIA64State, pr\[i\]\), pr_names\[i\]\);\s*\}",
        translator, "IA-64 predicate TCG globals",
    )
    get_match(r"uint8_t current_ri;", check.load(root, "target/ia64/translate/translate.h"),
              "restart-cache RI width")
    state = check.load(root, "target/ia64/cpu.h")
    get_match(r"uint64_t nat\[2\];", state, "native NaT word layout")
    suppression = get_match(r"#define IA64_PSR_FAULT_SUPPRESS_MASK\s*\\\s*\(([^)]+)\)", state,
                            "slot suppression mask")[1]
    bitfields = [name.strip() for name in suppression.split("|")]
    for name, shift in (("IA64_PSR_ID", 37), ("IA64_PSR_DA", 38), ("IA64_PSR_DD", 39),
                        ("IA64_PSR_ED", 43), ("IA64_PSR_IA", 45)):
        get_match(rf"#define {name}\s+\(1ULL << {shift}\)", state, f"PSR {name}")
    require(set(bitfields) == {"IA64_PSR_ID", "IA64_PSR_DA", "IA64_PSR_DD", "IA64_PSR_ED", "IA64_PSR_IA"},
            "changed slot suppression mask")
    opcode_table = check.load(root, "target/ia64/decode/opcode.inc")
    ordinal = {name: index for index, name in enumerate(re.findall(r"IA64_OPCODE\((\w+),", opcode_table))}
    for name, digest in (alu.CLASSIFIERS | TRANSLATOR_SLICE).items():
        body = fixed(translator, name, digest)
        for opcode in FORMS:
            require(not re.search(rf"\bIA64_OP_{opcode}\b", body), f"Changed {opcode} control in {name}")
            for first, last in re.findall(r"opcode>=IA64_OP_(\w+)&&opcode<=IA64_OP_(\w+)", body):
                require(not ordinal[first] <= ordinal[opcode] <= ordinal[last],
                        f"Changed {opcode} opcode range in {name}")
    for opcode in FORMS:
        get_match(rf"^IA64_OPCODE\({opcode}, SYSTEM, false, UNKNOWN\)$", opcode_table,
                  f"{opcode} system dispatch and no destination")
    fixed(system, "ia64_gen_system", "4828ef9c82579aa3d10350fe985049b29319189cdf91ecc7e965779d1a592672")
    get_match(r"case IA64_OP_MF:\s*case IA64_OP_MF_A:\s*tcg_gen_mb\(TCG_MO_ALL\);\s*break;",
              system, "MF/MF.A common generator")
    get_match(r"return IA64_GEN_CONTINUE;\s*}\s*$", system, "MF/MF.A generator completion")
    get_match(r"case IA64_OP_SYNC_I:\s*case IA64_OP_FWB:\s*break;",
              system, "empty SYNC.I/FWB system arms")
    for opcode, instruction in (("SRLZ", 1), ("SRLZ_D", 0)):
        get_match(
            rf"case IA64_OP_{opcode}:\s*"
            rf"gen_helper_tlb_serialize\(tcg_env, tcg_constant_i32\(1\),\s*"
            rf"tcg_constant_i32\({instruction}\)\);\s*"
            r"ia64_gen_exit_to_slot_completed\(ctx, insn->address, insn->slot \+ 1,\s*"
            r"insn->address, record_iipa,\s*track_psr_suppression\);\s*"
            r"if \(skip == NULL\) \{\s*return IA64_GEN_NORETURN;\s*\}\s*break;",
            system, f"{opcode} helper operands and qualified exit",
        )
    for path, methods in GENERIC_OPERATIONS.items():
        source = check.load(root, path)
        for name, digest in methods.items():
            fixed(source, name, digest)
    opcodes = check.load(root, "include/tcg/tcg-opc.h")
    signatures = {
        "mb": "0, 0, 1", "brcond": "0, 2, 2", "set_label": "0, 0, 1",
        "mov": "1, 1, 0", "and": "1, 2, 0", "or": "1, 2, 0", "xor": "1, 2, 0",
        "ld": "1, 1, 1", "st": "0, 2, 1", "st8": "0, 2, 1",
        "extract": "1, 1, 2", "shl": "1, 2, 0", "shr": "1, 2, 0",
        "extrl_i64_i32": "1, 1, 0",
    }
    for opcode, counts in signatures.items():
        get_match(rf"^DEF\({opcode}, {counts},", opcodes, f"typed TCG {opcode}")
    get_match(r"^typedef enum TCGType \{\s*TCG_TYPE_I32,\s*TCG_TYPE_I64,", check.load(root, "include/tcg/tcg.h"),
              "TCG type tags")


def generate(root, *, include_decoder=True, include_helper_tail=True):
    verify_paths(root)
    common = (check.HERE / "Bundle.lean.inc").read_text(encoding="utf-8")
    stop = get_match(r"(?ms)^def templateAddStop .*?(?=^def chosenWireRoute)", common,
                     "slot stop projection")[0]
    slot = add.generate(root, check.generate(root))
    return "\n".join((
        re.sub(r"(?m)^import .*\n", "", slot),
        bundle.lift_decoder(root, FORMS) if include_decoder else "",
        "namespace IA64Add\nopen FullDecodeSpec FullDecodeImplementation\n" + stop + "end IA64Add",
        (HERE / "FenceEmission.lean.inc").read_text(encoding="utf-8"),
        generic_tail.generate(root) if include_helper_tail else "",
        (check.HERE / "GenericBookkeeping.lean.inc").read_text(encoding="utf-8"),
        (HERE / "FenceTail.lean.inc").read_text(encoding="utf-8"),
        (HERE / "SystemM24.lean.inc").read_text(encoding="utf-8"),
    ))
