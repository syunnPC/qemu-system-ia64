# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind M45/M47 purge instructions to typed generic TCG publication."""

from hashlib import sha256
from pathlib import Path

from Integer.check import cases, compact, function, require, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed


OPCODES = ("PTC_L", "PTC_G", "PTC_GA", "PTC_E", "PTR_D", "PTR_I")
HELPERS = ("ptc_purge", "ptr_purge")
SOURCE_PINS = {
    "target/ia64/translate/gen-system.c": {
        "ia64_request_exit_after_bundle": "f8f7abcd6e6e88952c0d9a556cff11816e51d8884e9ad9e8630b5cb2279474eb",
    },
    "target/ia64/translate/translate.c": {
        "ia64_gen_prepare_insn": "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703",
        "ia64_gen_dispatch": "3bc4394b720eecbf04ab698867bd569d144c6b7f4d41adce9a1d07e495e2755b",
        "ia64_gen_insn": "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d",
        "ia64_gen_sync_ip_for_helper": "53bba071d1c1f6103ecf7502ee33607ff02607d2f71c3dd7fefb2f936be5b948",
        "ia64_gen_check_privileged": "620248de833bf8caa0e491a883d919f318dc483f1ffdb98ccab8780d05735112",
        "ia64_gen_check_nat_register": "0a1676f2f32a24323ba5a87fe5e1142e1dab0faf000a4865867720c9968e5af6",
        "ia64_gen_check_nat_consumption": "38757c4729da981b7c099a0fce084307b271fe00ef1ee14c53bb604dbdb49346",
        "ia64_gen_memory_release": "2e2d611544395962fe4d9d3238fe24c45218a11715545115df495382006f79f5",
        "ia64_gr_src": "0367b74cf8a2173c363c30ab1647ddfef6968ea4426865f6b0df6dd5258e3b53",
        "ia64_nat_known": "8f49c86bb608b848edb1db827fced9ce54130df7e9f9bb9b63d482ff6d49f908",
        "ia64_gen_raise_exception": "be4f82afe4605984a398263e0b2ac956e2e511b313488836e1cbbba33a32b319",
        "ia64_gen_set_fault_slot": "0e7e53185772c27a8081b79722eb19a589a275fc076b9c9b7087c7018dca0cc0",
        "ia64_insn_fp_read_sets": "32fdfb44f4ba8b3e9ddac789eab820ea2c294399bf33aedb94381f3e82e4ef75",
        "ia64_insn_fp_write_sets": "8d22cfe1fd2a2b2d2d0221de8d36a7c408d8fb0c92b1b1692e7b19333fa17506",
        "ia64_insn_has_invalid_fp_target": "45c0306fd45d9f1874843c03e6a961af33c53e352d6c2f8597629a03bdd51be8",
        "ia64_insn_has_reserved_mask_field": "f5ac762856557dedc8a216db747d9e76ba97e2fe68e499374af09731c1cb297e",
        "ia64_insn_is_privileged": "38dc979633c187b6b6410a89988bb76e18ee51bdafecfb983a6c27ee901a39cd",
        "ia64_insn_psr_ic_must_be_clear": "79b33c238d4dc58bd8111efe4323a95a1aaf7383249625833c1dc9017a01309d",
        "ia64_insn_must_start_group": "e6a9778cf2790e83a486dbc1b9f58121e1bd2fc7b4be80cd4a785b74b5ce1722",
        "ia64_insn_must_end_group": "2c42f939cf9a45b413f750acbf9317b2db59c706e7acb837bba590f65463c52b",
        "ia64_insn_requires_slot2": "09698a1915bb7dd5e63fa04569edf89310894e6c8a599ed65c95e9f6dad04976",
        "ia64_insn_writes_gr_r1": "bd78788433b765d5d182dd911fff0cc99054f8a553dff2f8ee7eb8ef0622003a",
        "ia64_tr_translate_insn": "20bcdf87f0506b2138d5b738068091c1edb0625ebab566ba3c0c32dd5380cc38",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_brcondi_i64": "ec91dc180db5825de39980783b3b8bd04b0e3212778cef80f8c9351e2136c866",
        "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
        "tcg_gen_mb": "51501112619db7f3bb98c75582e11b566307780d307257c8a725c5df64574f81",
        "tcg_gen_brcond_i64": "f63f852171720bd13cf1d331896eeb376bc702d899ad4422fabe081d6423ea2b",
        "tcg_gen_movi_i64": "aca2e1ad21938bb6129a436ff5482ce468389ec2889c0a3f8820fb80df4c8dbc",
        "tcg_gen_st_i32": "12c7505e473a02cff1afc4e8159de7b8f740d136c926a248a2674682f1849e52",
    },
}

DISPATCH = {
    "PTC_L": "22b819d42f7c166cc0d0b56737323062be2752fa8d96e84c0e943bb413359e73",
    "PTC_G": "9e7b04eb080a1e0bfa11e1109500564363a72f097f77c39acbebe287b0b3112f",
    "PTC_GA": "80392a840501657535b510bb7ed285a3738edeafc3c20d84ef0831dfcdeef75f",
    "PTC_E": "8ef99dd555969921d9020e4d8324cab184a1bc5ea2c9373b9b0460ea36bcbe5e",
    "PTR_D": "13e3504ebba0b0fdc7f3a8bae3f265a78942cf4ec80fc1be56f8201ee29df835",
    "PTR_I": "4117649502062d68c0bf737b9d8ebf773a4e5946ef039911e5968c7382ba34b5",
}


def generate(root):
    for path, definitions in SOURCE_PINS.items():
        text = load(root, path)
        for name, pin in definitions.items():
            fixed(text, name, pin)
    modes = compact(load(root, "include/tcg/tcg-mo.h"))
    require(all(item in modes for item in (
        "TCG_BAR_STRL=0x20", "TCG_MO_LD_ST=0x04", "TCG_MO_ST_ST=0x08")),
        "changed generic release barrier mask")
    translator = compact(load(root, "target/ia64/translate/translate.c"))
    require("(TCG_BAR_STRL|TCG_MO_LD_ST|TCG_MO_ST_ST)" in translator and
            "ctx->restart.exit_after_bundle){db->is_jmp=IA64_DISAS_EXIT;" in translator,
            "changed release request or translation-block exit classification")
    source = load(root, "target/ia64/translate/gen-system.c")
    gen_system = function(stripped(source), "ia64_gen_system")
    start, end, body = switches(gen_system)[0]
    require(compact(gen_system[:start]) ==
            "constIA64SystemOperands*op=&insn->operands.system;"
            "constuint64_tnext_ip=insn->address+16;switch(insn->opcode)" and
            compact(gen_system[end + 1:]) == "returnIA64_GEN_CONTINUE;",
            "changed purge operand view or system continuation")
    dispatch = cases(body)
    opcode_table = compact(load(root, "target/ia64/decode/opcode.inc"))
    for name, pin in DISPATCH.items():
        require(sha256(compact(dispatch[name]).encode()).hexdigest() == pin and
                f"IA64_OPCODE({name},SYSTEM,false,UNKNOWN)" in opcode_table,
                f"changed purge code generation or classification for {name}")
    return Path(__file__).with_name("TlbPurgePublication.lean.inc").read_text(encoding="utf-8")
