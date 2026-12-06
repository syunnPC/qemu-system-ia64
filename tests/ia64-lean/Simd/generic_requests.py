# SPDX-License-Identifier: GPL-2.0-or-later
"""Bind packed SIMD requests through the portable TCG generation boundary."""

from hashlib import sha256
from pathlib import Path
import re

from Integer.check import cases, compact, require, switches
from SlotControl import check
from SlotControl.reify import fixed, function

HERE = Path(__file__).resolve().parent

SHIFT_OPCODES = ("PSHL2", "PSHL4", "PSHR2", "PSHR4", "PSHR2_U", "PSHR4_U")
COMPARE_OPCODES = ("PCMP1_EQ", "PCMP1_GT", "PCMP2_EQ", "PCMP2_GT", "PCMP4_EQ", "PCMP4_GT",
                   "PMAX1_U", "PMIN1_U", "PMAX2", "PMIN2")
OPCODES = ("PADD1", "PADD2", "PSUB1", "PSUB2", "PSHLADD2", "PSHRADD2", *SHIFT_OPCODES)


LIFTED = {
    "target/ia64/translate/gen-simd.c": {
        "ia64_simd_vece": "56b174da8e7441ae11c6353f561a778c2a13f07f4028496ebe83e0e2702ffb9a",
        "ia64_gen_vec_result_i64": "a45d7b32cb38cecfad9c31e21d00d1ac1f13a99b6f9404ab9be59a077689f63d",
        "ia64_simd_vec_temps": "67cb272e3cfceaa3d2c2c0007fc1b2a242b310140aa9ac6150d0d2fbf6f9a6ba",
        "ia64_gen_packed_vec_binary": "b768b5b5205792c21b386cf575b7571c6d120c941da467fd26a0aa779d8329db",
        "ia64_gen_packed_vec_shift": "00ebc480f0c33608c92bb123c455055652abd130b48478a3fb561d37b39fd851",
        "ia64_gen_packed_vec_shifti": "30dfa7fdaf6b81a1da4be775ad018b7805e84852e64c04b9193115371d0a4323",
        "ia64_gen_pshladd2_vec": "0562eb8b928b0d38810a8cd50693ceac3e3ad41ad96ee68b190f806ce133a9cd",
        "ia64_gen_pshradd2_vec": "7c83b5527525c4bb631d4cb4f99d10d8d4703aeff22b92a4b8ce1f83867a74c1",
        "ia64_gen_saturate_signed_i64": "6da51e33610faa1c5f3daedca93189e919c5ea2332f70ae4c121c7a38a230ffc",
        "ia64_simd_extract_lane": "803574b9e3091643c0f8178b858356065bf66014b71faab991eb13a47703ddfe",
        "ia64_simd_insert_lane": "237bd35779b4275d5f7ca40c475a38756d74279655a0b5da9e2e2f6dde729da1",
        "ia64_gen_pshr": "20973c7c27c17b4e058c532229d9b805d6c6072e6b4b31da4060abd470b3aa10",
        "ia64_gen_pshl": "984eb4d67d3c9c5ae5b0113a27d84e0c2a030b8139f43c81319feb696dfed67e",
        "ia64_gen_packed_wrap": "9bc90f0f511134952424e67e395845b9fca447d58d761fe9e0aa20f27ba3a1fb",
        "ia64_simd_lane_plan": "6873890fa5f2b8d012223e4945f82b76681b9abc011df545fe6972b579e58ff8",
    },
    "tcg/tcg-op-vec.c": {
        "do_op3": "292e87f19563eefe1719e9200879a34d963ead7c6f19d4d849d43c32222a9bc1",
        "do_shifti": "e03e9b03c5dc89a64b367cd9e5f3a80137d34948a24224c8a04b2514193a55b9",
        "do_shifts": "6e0d7eec71026afd5447b572e5fe579b99994a12830295e10bf19ae9a3cf7469",
        "tcg_gen_bitsel_vec": "16e0f1a7478fec525bc5dcd359205023e5128ff906e8d40aa30f7cccd8306172",
        "tcg_gen_not_vec": "85c074ef404b6ee2b985cf94b6bd89138deb592a32a72e6c0867e13b48950519",
        "tcg_gen_andc_vec": "7b496c12fbf0b8b1140b02861f7ad02ee27ff3192a1fe4ff737188049984e0a5",
        "tcg_gen_ssadd_vec": "1074a08caeed02cc637d98b1893e59466fe685d4e2f1bf5c827f863edd5dfdab",
        "tcg_gen_usadd_vec": "225218fb7a94805009749bccae6f5d2049b35ddf6d09a3cf565da2879990650f",
        "tcg_gen_sssub_vec": "530e621423b4ec58270dd898f0118945d8c7aac5a9f250b3c7a29bcbba19ae56",
        "tcg_gen_ussub_vec": "331e55c288b7590f9739e5670f90fc7592700253180b85751957c8a9168970c2",
        "tcg_gen_cmp_vec": "8204e87227f5d5712c401795ad82c517442e6ccd6964402846fd8f1e81adc74d",
        "do_minmax": "e285786be87e0b604afd504d7cfbe068b602fa485c0af317ee4954dbadd987c3",
        "tcg_gen_umin_vec": "2778f4887d4efbe2780981d18c90a8a5794b1c8a3cd9a63d02078f4c85810942",
        "tcg_gen_umax_vec": "47bb770bea0db8256dd8c39ea4879b653942cb0a78ff33d3aa2ec79e62a12921",
        "tcg_gen_smin_vec": "a12b55bc96f2111b7a1a991b38f8ff57cd6513eb4bb9f71314755ff3072f32ee",
        "tcg_gen_smax_vec": "10c8440e613d6316fcc02a56dd63f0e9c2be810d2660b4da4d9bf3dc984e6c8c",
        "tcg_gen_shli_vec": "fa7e1c1b211436ff891dfe0064fec3c886b3053c7bdfea8c5fa1c50f9192cc23",
        "tcg_gen_shri_vec": "69a922021cf8c53af28545ce8c199e726a0ff79dc15de79758b51996dc692061",
        "tcg_gen_sari_vec": "8870b3c4128700eb22d3813a442dc9c04621eae769e49779fe9a44dce487b1df",
        "tcg_gen_shls_vec": "c0d6064cadf1e4072f93ad49c68d9773a1cb9eac6e05103a7f73a634b2473792",
        "tcg_gen_shrs_vec": "0ef9340df2523ebd0e315c89f5fa5df8558555ac03cb2d39af349da76369cfab",
        "tcg_gen_sars_vec": "0b0c67fd7c68cc27fc56032b4133320c1339dd714ff34d5c4a4114503126d42b",
        "tcg_gen_dup_i64_vec": "ec845e48a1e4c9950c1c6246c5600d36f9754ebadeec3a14ac551063980d4703",
        "tcg_gen_mov_vec_i64": "d3dddffd7133523ebb1bb8df86f11c52e05fb6e2f244bf69008473ac4b55a735",
        "tcg_gen_st_vec": "0b5ade31a89d8ecfb4f9a67ea2636d68568461d2de7e056eded83fc4def0ed6a",
        "tcg_gen_mov_vec": "949f68f9aa4e4d6ad4815bbb5af1779596a145d2d4b0a281566b0aaaa700a6fe",
    },
    "tcg/tcg-op.c": {
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_sextract_i64": "5c25a7d8b4ea11221c82efaeebd0329419f83f6d12e73b9b5d20fd5d4dcf25a4",
        "tcg_gen_andi_i64": "3500de4d9ad6111ac6d50617b92260c7249fcced92c73cba2c1a2c84f8df759a",
        "tcg_gen_smin_i64": "5fa9aa5eaf1ff5773972c4a69d1de7de3d2e9fd2725aea51a7013bece492efee",
        "tcg_gen_smax_i64": "c3dfd5d07fb7e4992768c13980ad6cbc2d263f28ee81ff6ff913efd893c782cd",
        "tcg_gen_movcond_i64": "d0d5d42e11f6606b65e31c7f927cc2e2cbd339e904faf4b982cfa69ba485e1b4",
        "tcg_gen_extrl_i64_i32": "4a960f914f7cd09d577bdae85973d7f4409bfaf1c4d847d25c2b84523841b520",
        "tcg_gen_eqv_i64": "ed94abb354af29c4ebf89b7b04796eeea42451fbe3e7144d6e636d28bff681db",
        "tcg_gen_andc_i64": "9ac4c40f11b141d980d3381ddd373e9a65f0033f583e176b942f3dfbfc80d55f",
        "tcg_gen_not_i64": "bfd5848f499753bdbb74e9259a020d2a82d6d1720e42d720ef08efef1fb42781",
        "tcg_gen_shli_i64": "3bd6729e8ab872b3a256d4e6c7e76d539ca69e8d0b8236cbad593b90c58b906f",
        "tcg_gen_shri_i64": "183bd64646682ceb96ed1e4fdb30049bedc77154e35a54a39a7235b8728711e4",
        "tcg_gen_sari_i64": "f802e7a9cbd6ada30f0078eba153c3c6814338ccd12a8f1e2336d15962f9a121",
        "tcg_gen_mov_i64": "4e1f97f6a105fbe2fb73f2ebac8d6489dcac5c67906a4addd7cba9ed67a55810",
        "tcg_gen_and_i64": "97dda414a58c6828727c3a8d714aa399712a229c57f6aae3afa098f992e3a6de",
        "tcg_gen_add_i64": "ed66ba29c6e2c5fd54351c37214b289376036272e5092f85581cb190eb7ae482",
        "tcg_gen_sub_i64": "31a7e8687b7fb8c63ed086e5cd55277008e2692d79c2ae03ed0a46dc0e1016ff",
        "tcg_gen_or_i64": "b3984987f50bc79ad6aa01d3c49b3e39b89c52de3535bf3a65e4bfb91ce71d81",
        "tcg_gen_xor_i64": "66e6c5018c669824634b64fc829509a4a705b28d8741f07745e86d6275829348",
        "tcg_gen_shl_i64": "e8b5e2fb191a31ccd5a6f4c89ebdb219908babe006029fc62893e805ceee84c6",
        "tcg_gen_shr_i64": "8c03d392fc9bdfc6928a97259ae7935b26503d7f05bfa02708afc3e7cb6ef806",
        "tcg_gen_sar_i64": "7593079266e94fa2d19480b86777eb7b5a2967a034c274b77d3bd4f50768f1fe",
    },
    "tcg/tcg-op-gvec.c": {
        "gen_addv_mask": "0eaade91747ae51e85ac42987c58700783769320eea2b4637adc1453a5662089",
        "gen_subv_mask": "abbd382098d58f58904c797f57ec75131c193faa529c5cce64ca6beaabb28af8",
        "tcg_gen_vec_add8_i64": "1fe8d9791eb0de16a79884784ede11c988ac2cf9c3534ebbfe6700e213ed6c92",
        "tcg_gen_vec_add16_i64": "eb07b574e976d6149555e874fb93eaccb07bcba72dea0e6ba662e14d7f43c2da",
        "tcg_gen_vec_sub8_i64": "9245de7d8ffb0195373ab46851265592553912396f14780fcf6b9cfacc6f8c8c",
        "tcg_gen_vec_sub16_i64": "58f002c7fdd4ef1c1ce719d2b493cbd48927b51d6e07abfae955f871ddd84205",
    },
}

DISPATCH = (
    (('PADD1', 'PADD2', 'PSUB1', 'PSUB2'), "ebe48cb1028924500f1eecbdcb61618b79c7117d929a3a6a73d21e3b00d44040"),
    (('PSHLADD2',), "85a0f4b1a31dc3d6363f50547f08e411a56e7794778fc0975d8d5f69401cc6d8"),
    (('PSHRADD2',), "ad6505c8cb37a0687df95842d54467567bf8d1ef4e7f92f1a9c5d354b387c3bd"),
    (('PSHL2',), "41707479bd457ab1801a00f41d3bd4200e5d3b41b962c22be67fe1122b07907b"),
    (('PSHL4',), "ecb64063dc693babb1e561f708cbc3de043dc050ed17c48889d2c7f87ca4581b"),
    (('PSHR2',), "64045e786fa5f731a0b463ad47aae1b0b307b122299278ccc897514f30b71991"),
    (('PSHR4',), "0502b258b7bf9c820ded73fe558c15819df3cd8dc8711e1a559826052f4d94d1"),
    (('PSHR2_U',), "eb1ea632f87e13fd3aa0478436e57762ece942a16e2b6381e2626442f3bb81e3"),
    (('PSHR4_U',), "030366d170e6ff61d248f9d65cb2b025ce486edbe2a3d7d778dd7b36ae118241"),
    (('PCMP1_EQ', 'PCMP1_GT', 'PCMP2_EQ', 'PCMP2_GT', 'PCMP4_EQ', 'PCMP4_GT'), "69dd5d5b5b52252d160677bf0aa1ee7614a2c5f898139cdf0ebad4086c9e192a"),
    (('PMAX1_U', 'PMIN1_U', 'PMAX2', 'PMIN2'), "fb3105c74ea88f98d863d2de4620cabb89e1a9b1283cc39480b52985dc7d2137"),
)


def generate(root):
    for path, functions in LIFTED.items():
        source = check.load(root, path)
        for name, digest in functions.items():
            fixed(source, name, digest)
    emitter = check.load(root, "target/ia64/translate/gen-simd.c")
    dispatch, = switches(function(emitter, "ia64_gen_simd"))
    routes = cases(dispatch[2])
    for opcodes, digest in DISPATCH:
        for opcode in opcodes:
            require(sha256(compact(routes[opcode]).encode()).hexdigest() == digest,
                    f"changed {opcode} packed request route")
    types = check.load(root, "include/exec/memop.h")
    for size, vece in ((8, 0), (16, 1), (32, 2), (64, 3)):
        require(re.search(rf"\bMO_{size}\s*=\s*{vece}\s*,", types) is not None,
                f"changed {size}-bit vector element selector")
    return "\n".join((HERE / name).read_text(encoding="utf-8") for name in (
        "GenericNarrowRequest.lean.inc", "GenericNarrowBundle.lean.inc", "GenericShiftAddRequest.lean.inc",
        "GenericShiftRequest.lean.inc", "GenericShiftBundles.lean.inc", "GenericScalarPublication.lean.inc",
        "GenericFrontend.lean.inc",
    ))

