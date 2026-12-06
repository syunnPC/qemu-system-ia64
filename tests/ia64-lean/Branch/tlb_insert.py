# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind M41/M42 insertion instructions to typed generic TCG publication."""

from hashlib import sha256
from pathlib import Path

from Integer.check import cases, compact, function, require, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed, function as reify_function


OPCODES = ("ITC_D", "ITC_I", "ITR_D", "ITR_I")
HELPERS = ("itc_insert", "itr_insert")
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
        "ia64_gen_check_psr_ic_clear": "2c3462c424b7c2c3635e4df169bd602d507c922c15c1ca61638ab9e49e5e0fa2",
        "ia64_gen_check_register_index": "9eceb3eee54ad17ceee11f1c53cadce67faebf7dc7c29d6a4e821656cc2050ba",
        "ia64_gen_exit_to_slot_completed": "54f776cf304e39d6b255b1f99016b816bc989f1653436be1e91b39b3c4c335b8",
        "ia64_gen_exit_to_slot": "c92f3082d61faa75d1686b3f352b9fdd04a50a03d91110faaa54b15dcbda24b9",
        "ia64_gen_exit_to": "ec828681d37fcc346656d4f0de1efc653b3faa9524d14da91726bc6ecc73778d",
        "ia64_gen_check_static_native_traps": "d0524fa69b83f02857a5270fa5b2d7a879dd21739c3c7f678a21184ab8ecc062",
        "ia64_static_native_trap_needed": "4f987f0c47ab49f1bcd825fd49dc1bb25cc8b6a0e8e716077d01936ff688fa1a",
        "ia64_gen_save_fault_slot_from_ri": "0a05d199b181a8e53cbcfb42b6290f0b76bcf338b7b5df764805ff8406663367",
        "ia64_gen_store_instruction_group_start": "8821b371308e820549370fa9f895c68daf71d7360784be3ba724032d073580c6",
        "ia64_gen_clear_ri": "8d755d5559a5d61b197ec6dc41c1ac21819197bc5e7ead1802d55de9591883f0",
        "ia64_gen_set_ri": "b2bfb1878d65f29a476713bb63721d3c76c030c560eac87d07c52fdeeb7a3c50",
        "ia64_gen_check_nat_register": "0a1676f2f32a24323ba5a87fe5e1142e1dab0faf000a4865867720c9968e5af6",
        "ia64_gen_check_nat_consumption": "38757c4729da981b7c099a0fce084307b271fe00ef1ee14c53bb604dbdb49346",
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
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_brcond_i64": "f63f852171720bd13cf1d331896eeb376bc702d899ad4422fabe081d6423ea2b",
        "tcg_gen_movi_i64": "aca2e1ad21938bb6129a436ff5482ce468389ec2889c0a3f8820fb80df4c8dbc",
        "tcg_gen_st_i32": "12c7505e473a02cff1afc4e8159de7b8f740d136c926a248a2674682f1849e52",
    },
}

DISPATCH = {
    "ITC_D": "bb03425f4270db2dc76076e7116ded233d8ced1fa6f0e362ec49ac8e99d93b1c",
    "ITC_I": "4540a7b3314508d9752bbd868c24561e764fd6be33bbb3ea0463643425b27c3e",
    "ITR_D": "04c53c52cfee6fd4d94c3f6b67a2ab735fceff01beca414ab66796df147db251",
    "ITR_I": "0c742dd4ec5fe4e256bdad4f8d6bbe798716f3c0e3290ee4abd4b4678277979e",
}


def generate(root):
    for path, definitions in SOURCE_PINS.items():
        text = load(root, path)
        for name, pin in definitions.items():
            fixed(text, name, pin)
    source = load(root, "target/ia64/translate/gen-system.c")
    gen_system = function(stripped(source), "ia64_gen_system")
    start, end, body = switches(gen_system)[0]
    require(compact(gen_system[:start]) ==
            "constIA64SystemOperands*op=&insn->operands.system;"
            "constuint64_tnext_ip=insn->address+16;switch(insn->opcode)" and
            compact(gen_system[end + 1:]) == "returnIA64_GEN_CONTINUE;",
            "changed insertion operand view or system continuation")
    dispatch = cases(body)
    opcode_table = compact(load(root, "target/ia64/decode/opcode.inc"))
    for name, pin in DISPATCH.items():
        require(sha256(compact(dispatch[name]).encode()).hexdigest() == pin and
                f"IA64_OPCODE({name},SYSTEM,false,UNKNOWN)" in opcode_table,
                f"changed insertion code generation or classification for {name}")
    return Path(__file__).with_name("TlbInsertPublication.lean.inc").read_text(encoding="utf-8")
