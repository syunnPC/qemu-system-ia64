# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift the helper-backed SIMD data emissions to typed generic TCG IR."""

from hashlib import sha256
from pathlib import Path

from generic_requests import generate as generate_generic_requests
from Integer.check import cases, compact, require, switches
from SlotControl import check, generic_tail
from SlotControl.reify import fixed, function

HERE = Path(__file__).resolve().parent


PUBLISHED_FORMS = {
    "PAVG1": ".average false",
    "PSAD1": ".sad1",
    "PAVG2": ".average true",
    **{name: f".helper .{name.lower().replace('_', '')}" for name in (
        "PAVGSUB1", "PAVGSUB2", "PACK2_SSS", "PACK2_USS", "PACK4_SSS",
        "PMPY2_L", "PMPY2_R", "PMPYSH2", "PMPYSH2_U",
    )},
    **{f"{family.upper()}{size}_{suffix.upper()}":
        f".{family} .{width} {str(suffix == 'l').lower()}"
        for size, width in ((1, "byte"), (2, "halfword"), (4, "word"))
        for family, suffixes in (("mix", "lr"), ("unpack", "lh"))
        for suffix in suffixes},
}


def helper_emission(root):
    translator = check.load(root, "target/ia64/translate/translate.c")
    fixed(translator, "ia64_gr_src",
          "0367b74cf8a2173c363c30ab1647ddfef6968ea4426865f6b0df6dd5258e3b53")
    source = check.load(root, "target/ia64/translate/gen-simd.c")
    dispatch, = switches(function(source, "ia64_gen_simd"))
    routes = cases(dispatch[2])
    opcodes = compact(check.load(root, "target/ia64/decode/opcode.inc"))
    for opcode in ("MUX1", "MUX2"):
        require(f"IA64_OPCODE({opcode},SIMD,true,SOURCE_R2)" in opcodes,
                f"Changed {opcode} dispatch class")
    groups = (
        (("PADD4", "PSUB4"), "ebe48cb1028924500f1eecbdcb61618b79c7117d929a3a6a73d21e3b00d44040"),
        (("MUX1", "MUX2"), "ca1b96025c45c09759f241cf36c49b57fd8a57cd3ed7d847b0ad95e1826321ef"),
        (("PSAD1",), "795ecfe971cf8e0fb5a7a1cd80a35f29f1800206b9825b9334177a38cc8a770f"),
        (("SUM",), "8852d231489aa5ac74fcc80a4e943c1356626e7e51d23c13cb129e33ff390b85"),
        (("PAVG1", "PAVG2", "PAVGSUB1", "PAVGSUB2"),
         "306c40e3365e2bb2ce0cf5789c3bd5d8f4bbf79d88c0c64bb2545001c9c56a39"),
        (("PACK2_SSS", "PACK2_USS", "PACK4_SSS"),
         "ea9e33c8c87bca3fd1067b956e5b31ec90df2fd27904e8b4196638f8d3cc91a8"),
        (("PMPY2_L", "PMPY2_R", "PMPYSH2", "PMPYSH2_U"),
         "178768b2b15b7782a92c21c980ed19e3a2dbf3c59535c8338591ff5de752071c"),
    )
    for opcodes, digest in groups:
        for opcode in opcodes:
            require(sha256(compact(routes[opcode]).encode()).hexdigest() == digest,
                    f"Changed {opcode} helper data emission")
    for name, digest in {
        "ia64_gen_packed_equal": "1fbc951ae4b867b0c6f40a3944eb2eec44bf150abf385f6409fb1b8c3d86a12e",
        "ia64_gen_packed_average": "cc5ff8cad2582a4164de0c3fb3292fb26df46b805a23a22c21c6112be84290bb",
        "ia64_simd_lane_plan": "6873890fa5f2b8d012223e4945f82b76681b9abc011df545fe6972b579e58ff8",
        "ia64_gen_packed_wrap": "9bc90f0f511134952424e67e395845b9fca447d58d761fe9e0aa20f27ba3a1fb",
        "ia64_gen_mux1": "4227965164f5aa221819b4db9249d0df56563678cbcaf699d6c99ca3bf53be2c",
        "ia64_gen_mux2": "3b5f4f2de7451ff9b3be519c723980d55edf66a4ffaa65849d290101353a7abc",
        "ia64_gen_simd_mix": "ffe662c480c2f97160486ed57ba1a6556e56e5a70b8c88d9e601413d6f3df117",
        "ia64_gen_unpack": "bfa1b25e7fb2308a81b3d2fe46c331ba8af0ab8ec54868e396f4efe6990cd5f9",
        "ia64_simd_repeated_bit": "ef02abba1e87abeec8763b2027407a74ce7d607e55d8478e77ee3eadb98cc0dc",
    }.items():
        fixed(source, name, digest)
    packed_generic = check.load(root, "tcg/tcg-op-gvec.c")
    fixed(packed_generic, "tcg_gen_vec_add32_i64",
          "ade59adef1218a6a9ad833dd83462c0257d762d9931fe6e8ee4acf8c26f47696")
    fixed(packed_generic, "tcg_gen_vec_sub32_i64",
          "c39de531ad31ac2bc70cfe2d5f568ff83963de9bbe3f0cd6533fcd84a464fc68")
    generic = check.load(root, "tcg/tcg-op.c")
    for name, digest in {
        "tcg_gen_not_i64": "bfd5848f499753bdbb74e9259a020d2a82d6d1720e42d720ef08efef1fb42781",
        "tcg_gen_muli_i64": "09df18d47ad628244b49ebfa7b78e65473c0f6a218d35d710750ed8bff7d40d5",
        "tcg_gen_mul_i64": "c94a3f4be860a7ae08489995d56a6d257684a9312fdc3a35c5283675cc60f309",
        "tcg_gen_subi_i64": "de0cfd87d31325ecc7c1d7744823aeccc5bedf649ce06df0a3a5983c5b362a48",
        "tcg_gen_addi_i64": "2c11242e53180bb106a8016d3ff04091637cb970c497b4c551635655b0d10f37",
        "tcg_gen_sub_i64": "31a7e8687b7fb8c63ed086e5cd55277008e2692d79c2ae03ed0a46dc0e1016ff",
        "tcg_gen_shli_i64": "3bd6729e8ab872b3a256d4e6c7e76d539ca69e8d0b8236cbad593b90c58b906f",
        "tcg_gen_shl_i64": "e8b5e2fb191a31ccd5a6f4c89ebdb219908babe006029fc62893e805ceee84c6",
        "tcg_gen_deposit_i64": "f141d4ab803e301dfe6aa18f5330effb51728855fb0b66bda3e96e249ff7e587",
        "tcg_gen_op5ii_i64": "e864e407caed72de2f1f1bc6561dda8848108fede40a840b05b7a22d51e9177e",
        "tcg_gen_bswap64_i64": "3b0809998a40f6823c7f7134ee8e8823b28242c33761740960768152088f6ef7",
        "tcg_gen_ext8u_i64": "53105a2be414ef68ab9a57e5b57d547d3b40211c72d034cd399288ddaf011ca9",
        "tcg_gen_ext16u_i64": "5d4f7a3c35cb0e3e59fc7c1ae8a15ec904b000a05cb5b2959910937235f5323a",
        "tcg_gen_extract_i64": "91e3a95dd5027e1b03f699b95bcd2f21015a8eaffa39cf126e303a65bf0f8132",
        "tcg_gen_shri_i64": "183bd64646682ceb96ed1e4fdb30049bedc77154e35a54a39a7235b8728711e4",
        "tcg_gen_shr_i64": "8c03d392fc9bdfc6928a97259ae7935b26503d7f05bfa02708afc3e7cb6ef806",
        "tcg_gen_add_i64": "ed66ba29c6e2c5fd54351c37214b289376036272e5092f85581cb190eb7ae482",
    }.items():
        fixed(generic, name, digest)
    vector = check.load(root, "tcg/tcg-op-vec.c")
    for name, digest in {
        "do_minmax": "e285786be87e0b604afd504d7cfbe068b602fa485c0af317ee4954dbadd987c3",
        "do_op3": "292e87f19563eefe1719e9200879a34d963ead7c6f19d4d849d43c32222a9bc1",
        "tcg_gen_cmp_vec": "8204e87227f5d5712c401795ad82c517442e6ccd6964402846fd8f1e81adc74d",
        "vec_gen_2": "5faa1b3935cb97d8d7a53f9d87cd821a11e47eb51b41c656f7ecf9ff0d56cfab",
        "vec_gen_3": "16b6b1db970d22008201247c3dfc2ee5a1931b08be81b38eec0b8f9243682c5a",
        "vec_gen_4": "b66bcf4573b78079ca9af07348961a99cbbc89507bee51071b75929a9bec0ff4",
        "vec_gen_6": "250999655c7e6be543943b50dbffd8e23e578239334194c24439021fadfe90c6",
        "vec_gen_ldst": "4f26692d5345f24fd7fef47089f158f467334b4fdf62a2dfb91e4f1fb00a6cf6",
    }.items():
        fixed(vector, name, digest)
    return "\n".join((
        generic_tail.generate(root, extra_helpers=("simd_pavg", "simd_pack", "simd_pmpy",
                                                    "simd_pcmp", "simd_pminmax",
                                                    "simd_psad1", "simd_sum", "simd_pshladd2")),
        (HERE.parent / "SlotControl" / "GenericBookkeeping.lean.inc").read_text(encoding="utf-8"),
        (HERE / "HelperEmission.lean.inc").read_text(encoding="utf-8"),
        (HERE / "AverageEmission.lean.inc").read_text(encoding="utf-8"),
        (HERE / "PermutationEmission.lean.inc").read_text(encoding="utf-8"),
        (HERE / "CompareEmission.lean.inc").read_text(encoding="utf-8"),
        (HERE / "MuxEmission.lean.inc").read_text(encoding="utf-8"),
        (HERE / "MuxByteEmission.lean.inc").read_text(encoding="utf-8"),
        (HERE / "WordWrapEmission.lean.inc").read_text(encoding="utf-8"),
    ))


def comparison_selectors():
    from compare import COMPARE, EXTREMA

    out = ["namespace IA64Simd.Emission", "open IA64GenericTail (Abi)",
           "def cCompareSelector : CompareForm → Bool × Nat"]
    out += [f"  | .{name} => ({str(is_compare).lower()}, {sel})"
            for entries, is_compare in ((COMPARE, True), (EXTREMA, False))
            for name, _, sel in entries]
    out += ["""def cCompareDescriptor (form : CompareForm) : LaneWidth × VecRelation × BitVec 32 :=
  let (compare, tag) := cCompareSelector form
  if compare then
    (if tag ≤ 1 then .byte else if tag ≤ 3 then .halfword else .word,
      if tag % 2 = 0 then .equal else .signedGreater, BitVec.ofNat 32 tag)
  else
    (if tag ≤ 1 then .byte else .halfword,
      if tag = 0 then .unsignedMax else if tag = 1 then .unsignedMin else
        if tag = 2 then .signedMax else .signedMin, BitVec.ofNat 32 tag)

def compareDescriptor : CompareForm → LaneWidth × VecRelation × BitVec 32"""]
    widths = {8: "byte", 16: "halfword", 32: "word"}
    relations = {"pmax1_u": "unsignedMax", "pmin1_u": "unsignedMin",
                 "pmax2": "signedMax", "pmin2": "signedMin"}
    for form, width, sel in COMPARE + EXTREMA:
        relation = relations.get(form, "signedGreater" if sel % 2 else "equal")
        out.append(f"  | .{form} => (.{widths[width]}, .{relation}, {sel})")
    out += ["""theorem compareDescriptorPublication (form : CompareForm) :
    cCompareDescriptor form = compareDescriptor form := by
  cases form <;> rfl

theorem decodedCompareRequestPublication {Label : Type} [DecidableEq Label]
    (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (form : CompareForm) (caps : VecChoices) (dst left right : Fin 128) :
    (let (width, op, sel) := cCompareDescriptor form;
      cCompareOps (Label := Label) host abi site width op sel caps dst left right) =
    (let (width, op, sel) := compareDescriptor form;
      compareOps abi site width op sel caps dst left right) := by
  rw [compareDescriptorPublication]
  cases form <;> exact compareRequestPublication host abi site _ _ _ caps dst left right

end IA64Simd.Emission"""]
    return "\n".join(out)


def generate(root):
    control = HERE.parent / "SlotControl" / "AluSlotPublication.lean.inc"
    proof = (HERE / "SelectedEmission.lean.inc").read_text(encoding="utf-8")
    mux = "\n".join((HERE / name).read_text(encoding="utf-8")
                    for name in ("MuxSlot.lean.inc", "MuxByteSlot.lean.inc"))
    wrap = (HERE / "WordWrapSlot.lean.inc").read_text(encoding="utf-8")
    contracts = "\n".join(
        f"theorem publish_{opcode} : publishedPacked ({form}) := bundlePublication ({form})"
        for opcode, form in PUBLISHED_FORMS.items()
    )
    return "\n".join((helper_emission(root), control.read_text(encoding="utf-8"),
                      proof, mux, wrap, comparison_selectors(), "namespace IA64Simd.Emission",
                      contracts, "end IA64Simd.Emission", generate_generic_requests(root)))
