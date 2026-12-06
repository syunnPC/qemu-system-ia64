# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind M46 address and access-key queries to typed generic TCG publication."""

from hashlib import sha256
from pathlib import Path

from Integer.check import cases, compact, function, require, stripped, switches
from SlotControl.check import load
from SlotControl.reify import fixed, function as reify_function


OPCODES = ("TPA", "TAK", "THASH", "TTAG")
HELPERS = ("tpa", "tak", "thash", "ttag")
SOURCE_PINS = {
    "target/ia64/translate/translate.c": {
        "ia64_gen_prepare_insn": "0e4c08174cef80aa042f7113ee5322250e92b3da80876b4cc48dcae3062ae703",
        "ia64_gen_dispatch": "3bc4394b720eecbf04ab698867bd569d144c6b7f4d41adce9a1d07e495e2755b",
        "ia64_gen_insn": "340706a890cd42d117ccc06055de41fd16c333d5294b2912fc5e189ad229ac6d",
        "ia64_gen_sync_ip_for_helper": "53bba071d1c1f6103ecf7502ee33607ff02607d2f71c3dd7fefb2f936be5b948",
        "ia64_gen_check_privileged": "620248de833bf8caa0e491a883d919f318dc483f1ffdb98ccab8780d05735112",
        "ia64_gen_check_virtualization": "95bc28101c55b88fc8f7755c58e3808fcb86d6b60d81469b13c21db4d29225d9",
        "ia64_gen_check_nat_consumption": "38757c4729da981b7c099a0fce084307b271fe00ef1ee14c53bb604dbdb49346",
        "ia64_gen_va_unimplemented": "8de71747c65846f94aa46906cfcbd2b36010218b8b8c70c0e5b25b2500e166b4",
        "ia64_gen_gr_nat_from_1_or_unimplemented_va": "b55edce65ac9ea3cac2aa0784bbaab424f6a0a03806b71f1081ee4cdf025be43",
        "ia64_gen_gr_nat_assign_masked": "0fd43dcbef5631a3f1b50a9af5f398477537ed3fe1e888cb1b4088f55a8b8025",
        "ia64_gen_gr_nat_assign": "110470c6a770ea67a4a3251735df184bd43eb4a9b29cb95c2815aa50e863bc4d",
        "ia64_gen_gr_nat_set": "04253370595722eaaf2a61014d898133b32534f4946ba6d3cf9acf0b1152d844",
        "ia64_gen_gr_nat_clear": "88d9a97e1c3bebefc21a1b185102f57e5f7376b32ee9959f7cb41ec249c7158f",
        "ia64_gen_gr_nat_read": "a4147dc7899d6eb6b21907930c617c4aa6cfe15418d6a2f0d45eaf918b97023c",
        "ia64_gen_gr_write_nat_clear": "e1fb633228019de1d29e1c611352d113951c1975ae76a66ac9691161616aea86",
        "ia64_gen_note_stacked_gr_write": "0f6d9ad83a04614eff929c5223b1d63831fc23ac1bebecc3a9e2f1ea010906cb",
        "ia64_gen_check_gr_in_frame": "4b9ca805eec9cdc795b6bad464a631a2df1fe0d1dbb570268fb29b134db04485",
        "ia64_gr_src": "0367b74cf8a2173c363c30ab1647ddfef6968ea4426865f6b0df6dd5258e3b53",
        "ia64_insn_nat_known": "6092743aaa45bdb579a7379c06aa66dd7bbfaae5fa68844d63b1ff9025cfc530",
        "ia64_gen_raise_exception": "be4f82afe4605984a398263e0b2ac956e2e511b313488836e1cbbba33a32b319",
        "ia64_insn_is_privileged": "38dc979633c187b6b6410a89988bb76e18ee51bdafecfb983a6c27ee901a39cd",
        "ia64_insn_writes_gr_r1": "bd78788433b765d5d182dd911fff0cc99054f8a553dff2f8ee7eb8ef0622003a",
        "ia64_insn_has_illegal_register": "4efa09e06e7b784d8284540fc5dd9e18bfb7d05e31ae289f3d8cd7e220223449",
        "ia64_insn_fp_read_sets": "32fdfb44f4ba8b3e9ddac789eab820ea2c294399bf33aedb94381f3e82e4ef75",
        "ia64_insn_fp_write_sets": "8d22cfe1fd2a2b2d2d0221de8d36a7c408d8fb0c92b1b1692e7b19333fa17506",
        "ia64_tr_translate_insn": "20bcdf87f0506b2138d5b738068091c1edb0625ebab566ba3c0c32dd5380cc38",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_brcondi_i64": "ec91dc180db5825de39980783b3b8bd04b0e3212778cef80f8c9351e2136c866",
        "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_brcond_i64": "f63f852171720bd13cf1d331896eeb376bc702d899ad4422fabe081d6423ea2b",
        "tcg_gen_movi_i64": "aca2e1ad21938bb6129a436ff5482ce468389ec2889c0a3f8820fb80df4c8dbc",
        "tcg_gen_mov_i64": "4e1f97f6a105fbe2fb73f2ebac8d6489dcac5c67906a4addd7cba9ed67a55810",
        "tcg_gen_shri_i64": "183bd64646682ceb96ed1e4fdb30049bedc77154e35a54a39a7235b8728711e4",
        "tcg_gen_neg_i64": "eafb7fea53cf1e91c659c14d7a543c0670f879236bb64528714b6cf2d1fca88a",
        "tcg_gen_xor_i64": "66e6c5018c669824634b64fc829509a4a705b28d8741f07745e86d6275829348",
        "tcg_gen_setcond_i64": "cfd3a79c8f41b93861ca327974d0c7b9e38c55499fca2581880c58a52dfefe14",
        "tcg_gen_setcondi_i64": "92a8408c2c2d09a9ea886b91739768d8f323c7f612d5ec44cadb10413bac2b75",
        "tcg_gen_movcond_i64": "d0d5d42e11f6606b65e31c7f927cc2e2cbd339e904faf4b982cfa69ba485e1b4",
        "tcg_gen_st_i64": "faaff49b6378d2fc7f369c32414cf704e5c1fae8cc343a2de3e37cff37fd8c0b",
    },
}

DISPATCH = {
    "TPA": "b64dc1b32b3f24f07d2723613e86dd201658cca9a98a846538d13005b96218d1",
    "TAK": "0bca7b9b85c408823c3be2b2af95ed2e82e918f37de9e29adef744ac1ff2e2dd",
    "THASH": "0bca7b9b85c408823c3be2b2af95ed2e82e918f37de9e29adef744ac1ff2e2dd",
    "TTAG": "0bca7b9b85c408823c3be2b2af95ed2e82e918f37de9e29adef744ac1ff2e2dd",
}


def generate(root):
    for path, definitions in SOURCE_PINS.items():
        text = load(root, path)
        for name, pin in definitions.items():
            fixed(text, name, pin)
    cpu = compact(load(root, "target/ia64/cpu.h"))
    require(all(anchor in cpu for anchor in (
        "#defineIA64_PSR_VM(1ULL<<46)",
        "#defineIA64_PSR_CPL_MASK(3ULL<<32)",
        "#defineIA64_ISR_NA(1ULL<<35)",
        "IA64_EXCP_PRIVILEGED_OP=25,", "IA64_EXCP_VIRTUALIZATION=33,")),
        "changed address-query guard constants")
    source = load(root, "target/ia64/translate/gen-system.c")
    gen_system = function(stripped(source), "ia64_gen_system")
    start, end, body = switches(gen_system)[0]
    require(compact(gen_system[:start]) ==
            "constIA64SystemOperands*op=&insn->operands.system;"
            "constuint64_tnext_ip=insn->address+16;switch(insn->opcode)" and
            compact(gen_system[end + 1:]) == "returnIA64_GEN_CONTINUE;",
            "changed address-query operand view or system continuation")
    dispatch = cases(body)
    opcode_table = compact(load(root, "target/ia64/decode/opcode.inc"))
    for name, pin in DISPATCH.items():
        nat = "CLEAR" if name in ("TPA", "TAK") else "R3_OR_UNIMPLEMENTED_VA"
        require(sha256(compact(dispatch[name]).encode()).hexdigest() == pin and
                f"IA64_OPCODE({name},SYSTEM,true,{nat})" in opcode_table,
                f"changed address-query code generation or classification for {name}")
    return Path(__file__).with_name("TranslationQuerySlot.lean.inc").read_text(encoding="utf-8")
