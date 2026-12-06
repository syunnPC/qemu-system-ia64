# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the shared TCG request-to-operation tail."""

import re
from pathlib import Path

from HelperEmitters import check as wrappers
from Integer.check import compact, require
from SlotControl import check
from SlotControl.reify import fixed, recognize

HELPERS = ("write_pr", "read_pr", "mov_rrgr_read", "raise_exception", "raise_nat_consumption",
           "instruction_debug", "clear_psr_fault_suppression",
           "check_native_traps", "tlb_serialize")

BODIES = {
    "tcg/tcg.c": {
        "tcg_op_alloc": "be2373b6bcd557268ecb0f80b52ae2ac69286174e00fbce5926663261a181e0e",
        "tcg_emit_op": "85f20998da80ebd3ec6e95c5334c347f387c7ce08894056291d55b1394579481",
        "tcg_gen_callN": "bb46b24aa6a59a83e99af6143903f26f01775052e5a43e87319474cd417e9371",
        "init_call_layout": "2f88e7d14d81c9e8ea97ea4c5fb9afbe972be52e61405fa1de6d4b59e0adc462",
        "layout_arg_1": "665a1367ca187a3d0259ea25d3ea48be561e59c324a039663340564e6660bc19",
        "layout_arg_even": "f94bab287c428f290d7ab7243441a5220d7ff862e541566e163c1474fbf3b5b5",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_op2_i64": "1ba09b03277861151bb104532674b15cb749ba6e84de52e154f2f8f92230b6e8",
        "tcg_gen_op3_i64": "f87ebfc8f81e4ef1685b291ea30e0a4e03e32ca55f83c6fe2b51dcbddf9c9271",
        "tcg_gen_op3": "f5c1f1fe1ee3a9d596c00f898023aedb49662ac50a7b5109d295d090430b5eb2",
        "tcg_gen_op4": "8b5643ef468b9efc9808abb2b97b6f50687a83601e573ecbacb911ce2b724f7d",
        "tcg_gen_movi_i64": "aca2e1ad21938bb6129a436ff5482ce468389ec2889c0a3f8820fb80df4c8dbc",
        "tcg_gen_mov_i64": "4e1f97f6a105fbe2fb73f2ebac8d6489dcac5c67906a4addd7cba9ed67a55810",
        "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
        "tcg_gen_ori_i64": "6b8ffe10b5993200f000f1e7369102b18fe206f2513d19f37724a8a68cb7d1fb",
        "tcg_gen_xori_i64": "79ddd3330780525fe7f1812fa79ff7505e3e81847de9a6bcd49892787c4f4770",
        "tcg_gen_and_i64": "97dda414a58c6828727c3a8d714aa399712a229c57f6aae3afa098f992e3a6de",
        "tcg_gen_or_i64": "b3984987f50bc79ad6aa01d3c49b3e39b89c52de3535bf3a65e4bfb91ce71d81",
        "tcg_gen_xor_i64": "66e6c5018c669824634b64fc829509a4a705b28d8741f07745e86d6275829348",
        "tcg_gen_ldst_op_i64": "0fb59ebe4b400bc51e48b7e75c56e47e2e5ce4369fc1a4c64373e5144f75ed86",
        "tcg_gen_ldst_op_i32": "a202d0ab511e0e8c8985861366b8dc20551308a12825beed4e3c0a99f3ccb3d4",
        "tcg_gen_ld_i64": "3e0c83aeaeed86d0fdd8e59159495a8e4792975e0d2e9a47d2576ff8f4fab5d1",
        "tcg_gen_st_i64": "faaff49b6378d2fc7f369c32414cf704e5c1fae8cc343a2de3e37cff37fd8c0b",
        "tcg_gen_st_i32": "12c7505e473a02cff1afc4e8159de7b8f740d136c926a248a2674682f1849e52",
        "tcg_gen_st8_i32": "bdc958ff423677680736ca5aa87a83ae262e07bf22cf99388163bb4bed207b30",
        "tcg_gen_goto_tb": "c35da3faaada535406744f7edb045ecd08d031128a4abd7edfc8b29e2fb8f3a1",
        "tcg_gen_exit_tb": "7922ff95af6a5a0b3255627823b901800e8545d9d7cf2c3983f2a0e70d9190c2",
        "tcg_gen_lookup_and_goto_ptr": "c51aeb5969c9ca27ad4ab3dcc0b352255ce39ca90f2797158f5b5b8e55b4c1bc",
        "tcg_gen_op1": "2d6877d0b76efc94d144d404c9de5513288e37155c7c8403511b0a2e081751b7",
        "tcg_gen_op1i": "9b550c6b96008590b65db5fea83d9491c1313f50a17d04150a9c8c3fc892aae7",
        "tcg_gen_op2": "3147cfa160a5460b2acc4668105f121603851477ca51ca0ac826494b753a5695",
        "tcg_gen_plugin_cb": "8a99341286e30fea410d6dccbba7720b996c08ab4375d8a22d1f5ca80a7f5128",
        "tcg_gen_extu_i32_i64": "52b2e15ce3661c50af693b6a956c2853fb2ed2b7b66d59fd9cc798f642110503",
        "tcg_gen_brcondi_i64": "ec91dc180db5825de39980783b3b8bd04b0e3212778cef80f8c9351e2136c866",
        "tcg_gen_brcond_i64": "f63f852171720bd13cf1d331896eeb376bc702d899ad4422fabe081d6423ea2b",
        "tcg_gen_op4ii_i64": "671e4b5497166ab4113e6715863820e4675e4503e7ad1bc139772d64c14f258c",
        "gen_set_label": "c1c24d980e4c7159ccf04c8bebf6b0008a0e7076ea9563d0ed5667f0037eebff",
        "add_as_label_use": "9676767e63de86fa0f2f19262c7672b94bc772d828b25a5d62bb93bc85e8df39",
    },
    "tcg/region.c": {
        "tcg_splitwx_to_rx": "a8c7b70f6eb4796b5352a72b8ba2671b2b31dbd97c3709bd481ffaee1481aaf5",
    },
}


def generate(root, *, extra_helpers=()):
    helpers = (*HELPERS, *extra_helpers)
    for path, bodies in BODIES.items():
        text = check.load(root, path)
        for name, digest in bodies.items():
            fixed(text, name, digest)

    translator = check.load(root, "target/ia64/translate/translate.c")
    recognize(translator, "ia64_gen_lookup_or_exit", """
        if (ctx->base.tb->flags & IA64_TB_FLAG_IRQ_DEFER) {
            tcg_gen_exit_tb(NULL, 0);
        } else {
            tcg_gen_lookup_and_goto_ptr();
        }
    """)

    tcg_header = check.load(root, "include/tcg/tcg.h")
    recognize(tcg_header, "tcg_splitwx_to_rx", "return rw ? rw + tcg_splitwx_diff : NULL;")
    require("#ifUINTPTR_MAX==UINT32_MAXTCG_TYPE_PTR=TCG_TYPE_I32,#elseTCG_TYPE_PTR=TCG_TYPE_I64,"
            in compact(tcg_header), "changed generic TCG pointer type classification")
    heads = check.load(root, "include/exec/helper-head.h.inc")
    require("#definedh_typecode_i322" in compact(heads) and
            "#definedh_typecode_ptr6" in compact(heads), "changed unsigned argument type codes")
    plugin = check.load(root, "accel/tcg/plugin-gen.c")
    recognize(plugin, "plugin_gen_disable_mem_helpers", """
        if (tcg_ctx->plugin_insn) {
            tcg_gen_plugin_cb(PLUGIN_GEN_AFTER_TB);
        }
    """)
    plugin_header = compact(check.load(root, "include/exec/plugin-gen.h"))
    require("staticinlinevoidplugin_gen_disable_mem_helpers(void){}" in plugin_header,
            "changed disabled plugin marker behavior")
    stages = re.search(r"enum plugin_gen_from \{([^}]+)\};", plugin)
    require(stages is not None, "missing plugin marker discriminator")
    identifiers = [item.strip() for item in stages[1].split(",") if item.strip()]
    require(all(item.isidentifier() for item in identifiers), "nonsequential plugin discriminator")
    after_tb = identifiers.index("PLUGIN_GEN_AFTER_TB")

    records, rows = wrappers.declarations(root)
    subset = {name: records[name] for name in helpers}
    selected = [row[0] for row in wrappers.HELPER_ROWS.finditer(rows)
                if any(re.search(rf"\({name},", row[0]) for name in helpers)]
    runtime = check.load(root, "accel/tcg/tcg-runtime.h")
    lookup = re.search(r"^DEF_HELPER_FLAGS_1\(lookup_tb_ptr, TCG_CALL_NO_WG_SE, cptr, env\)$",
                       runtime, re.M)
    require(lookup is not None, "changed generic lookup helper signature")
    subset["lookup_tb_ptr"] = ("cptr", ["env"], wrappers.FLAGS["TCG_CALL_NO_WG_SE"])
    selected.append(lookup[0])
    compiled = wrappers.ast_projection(subset, "\n".join(selected), root)
    layouts = wrappers.call_layouts(root)
    ast = wrappers.lean_module(subset, compiled, layouts).replace("import Std\n", "", 1)
    proof = Path(__file__).with_name("GenericTail.lean.inc").read_text(encoding="utf-8")
    return ast + "\n" + proof.replace("@PLUGIN_AFTER_TB@", str(after_tb))
