# SPDX-License-Identifier: GPL-2.0-or-later
"""Lift PAL queries whose numeric contracts are independent of cache timing."""

from pathlib import Path
import re

from Decode.check import get_match, uncomment
from Functions.source import CPU, PAL, RSE, compact
from SlotControl.reify import fixed, function

HERE = Path(__file__).resolve().parent
MODELS = "target/ia64/cpu.c"
PTCE_SOURCES = {
    "target/ia64/arch/mmu.c": {
        "ia64_mmu_ptc_purge": "de9220c879c1d0f24e7e88e3f61bf29b0ea16e6e4dfd11e4c2109d4f3fa73854",
        "ia64_mark_pending_purge_all_tc_env": "d12728cf0c226423456a387bbd51aebbea943c9d6beee8e64f2a6adfeffb3429",
        "ia64_mark_pending_purge_all_tc": "f4963ecc8224c7e579cb2ee7fe742ec9abec8ab54f09dfab396a57ced0d53070",
        "ia64_merced_dtlb1_invalidate_slot": "44ee82ae897339d5f969489f33864a10dd9ca694d7914aa3d90d12b151408288",
        "ia64_tlb_serialize": "9ed767650940e63bf3cabab490a272dfcd38c12348830d05d0b53c894e7134a7",
        "ia64_complete_pending_purges": "bb239caadfb187154ff04fe1160ee1bfff590da2f833d1ecc547caae6b1353e1",
    },
    "target/ia64/helper/helper-mmu.c": {
        "helper_tlb_serialize": "d9fcb4a4bdde4a2fd5f95d1c17bb51e435d232922ac417a193f8d13530e48684",
        "helper_ptc_purge": "feb43848a82127489fb092fc29f3718052a61a7819de1bb7a31cf0ec98523716",
    },
}

PROCEDURES = (
    ("PTCE_INFO", 6, "ptceInfo", "",
     "cPtceInfo s.gr", "ptceInfoResult s.gr", "",
     "pal_ptce_info", "ce5f02a089d71cf1459aabac8747eaed5fe87c1a61f6f4a90bd422d80843ec7b"),
    ("FIXED_ADDR", 12, "fixedAddress",
     " (cpuIndex : Word) (bounded : cpuIndex < 65536)",
     "cFixedAddress s.gr cpuIndex", "fixedAddressResult s.gr cpuIndex", "bounded",
     "pal_fixed_addr", "acb720d086f090d30d42ab655235fc3375f156109355652eae0507dc7c8022f6"),
    ("RSE_INFO", 19, "rseInfo", "",
     "cRseInfo s.gr", "rseInfoResult s.gr", "",
     "pal_rse_info", "1dbb9f049e0872590c6661d56ba75913f986ed19eabc00bdfccc0a1680660d02"),
    ("VERSION", 20, "version",
     " (release : Word) (model : release ∈ palDeclaredVersions)",
     "cVersion s.gr release", "versionResult s.gr release", "model",
     "pal_get_version", "ff34cbdbbf0c082fc56083607f3fe14c9bdce7b6084a16774cd00a29de1a28f2"),
)


def copy_info(pal, dispatch):
    get_match(r"^#define PAL_STATUS_ERROR\s+\(-3\)$", pal, "PAL generic error")
    get_match(r"^#define PAL_COPY_INFO\s+0x001E$", pal, "PAL COPY_INFO selector")
    if "casePAL_COPY_INFO:pal_copy_info(env);break;" not in dispatch:
        raise ValueError("Unexpected PAL COPY_INFO dispatch")
    fixed(pal, "pal_copy_info", "48ab2c6ddabec767e0458ec9f2fe5374cee42a5f80c03fdd774120e733989eca")
    copy = fixed(pal, "pal_copy_pal", "7cd00454942d8f4426c021e359309f03d87dea21444f02813c1abff70d821714")
    fields = {}
    for name in ("SIZE", "ALIGN"):
        value = get_match(rf"^#define PAL_COPY_BUFFER_{name}\s+(0x[0-9a-fA-F]+)ULL$",
                          pal, f"PAL copy buffer {name}")[1]
        fields[f"COPY_{name}"] = str(int(value, 16))
    payload = get_match(r"staticconstuint64_tpal_proc_words\[\]=\{((?:0x[0-9a-fA-F]+ULL,)+)\};",
                        copy, "PAL copied words")[1]
    fields["PAYLOAD_BYTES"] = str(payload.count(",") * 8)
    text = (HERE / "PalCopyInfo.lean.inc").read_text(encoding="utf-8")
    return re.sub(r"@([^@]+)@", lambda match: fields[match[1]], text)


def generate(root):
    pal = uncomment((root / PAL).read_text(encoding="utf-8"))
    cpu = uncomment((root / CPU).read_text(encoding="utf-8"))
    models = uncomment((root / MODELS).read_text(encoding="utf-8"))
    dispatch = compact(function(pal, "ia64_pal_dispatch"))
    for path, definitions in PTCE_SOURCES.items():
        source = uncomment((root / path).read_text(encoding="utf-8"))
        for method, digest in definitions.items():
            fixed(source, method, digest)
    system = uncomment((root / "target/ia64/translate/gen-system.c").read_text(encoding="utf-8"))
    ptce = get_match(r"case IA64_OP_PTC_E:([^:]+?)break;", system, "ptc.e emitter")[1]
    if compact(ptce) != (
        "ia64_gen_check_nat_register(insn,op->register_index);"
        "ia64_gen_sync_ip_for_helper(insn);ia64_gen_memory_release(insn);"
        "gen_helper_ptc_purge(tcg_env,ia64_gr_src(op->register_index),"
        "tcg_constant_i64(0),tcg_constant_i32(2),tcg_constant_i64(insn->raw),"
        "tcg_constant_i32(insn->slot));ia64_request_exit_after_bundle(ctx);"
    ):
        raise ValueError("Unexpected ptc.e emitter")
    serial = get_match(r"case IA64_OP_SRLZ:([^:]+?)break;", system, "srlz.i emitter")[1]
    if not compact(serial).startswith("gen_helper_tlb_serialize(tcg_env,tcg_constant_i32(1),tcg_constant_i32(1));"):
        raise ValueError("Unexpected instruction/data TLB serialization")
    procedures = []
    for sdm, index, name, extra, actual, reference, facts, method, digest in PROCEDURES:
        get_match(rf"^#define PAL_{sdm}\s+0x{index:04X}$", pal, f"PAL {sdm} selector")
        if f"casePAL_{sdm}:{method}(env);break;" not in dispatch:
            raise ValueError(f"Unexpected PAL {sdm} dispatch")
        fixed(pal, method, digest)
        parameters = " ".join(x for x in (
            "s.gr", "cpuIndex" if name == "fixedAddress" else "release" if name == "version" else "", facts
        ) if x)
        procedures.append(f'''
theorem {name}Portal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte){extra} (selector : s.gr 28 = {index})
    (_mode : staticCallMode {index} s.psr) (psr : staticCallPsr s.psr)
    (aligned : s.b0 &&& 15 = 0) (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s ({actual}) = queryReturn s ({reference}) := by
  exact normalQueryPortal {index} s entry identity tlb perm _ _ selector
    (by decide) (by decide) psr aligned mapped ({name}_matches {parameters})
''')
    for macro, value in (("GR_COUNT", "128"), ("STACKED_GR_BASE", "32")):
        get_match(rf"^#define IA64_{macro}\s+{value}$", cpu, f"RSE {macro}")
    get_match(r"^#define IA64_STACKED_GR_COUNT\s+\(IA64_GR_COUNT - IA64_STACKED_GR_BASE\)$",
              cpu, "physical stacked register count")
    get_match(r"uint64_t pgr\[IA64_STACKED_GR_COUNT\];", cpu, "physical stacked register file")
    rse = uncomment((root / RSE).read_text(encoding="utf-8"))
    # No eager-mode consumer in the RSE implementation. RSC is used
    # for privilege/endianness and to validate or decode explicit loadrs.
    rsc_uses = re.findall(r"[^\n]*env->ar_rsc[^\n]*", rse)
    expected = (
        "ia64_rsc_pl(env->ar_rsc),true,ia64_ip_bundle_addr(env->ip),",
        "(env->ar_rsc&IA64_RSC_BE)!=0,mmu_idx,ra);",
        "(env->ar_rsc&IA64_RSC_BE)!=0,",
        "env,addr,8,(env->ar_rsc&IA64_RSC_BE)!=0,mmu_idx,ra);",
        "((env->ar_rsc>>IA64_RSC_LOADRS_SHIFT)&IA64_RSC_LOADRS_MASK)&~7ULL;",
        "if((env->ar_rsc&IA64_RSC_MODE)!=0||",
    )
    if tuple(map(compact, rsc_uses)) != expected:
        raise ValueError("Changed RSE mode consumers; review PAL_RSE_INFO hints")
    source = uncomment((root / "cpu-common.c").read_text(encoding="utf-8"))
    fixed(source, "cpu_get_free_index", "ad36dfd335f0f5d206373b1fd66d4b00576262ed096de52516177a8377d17414")
    fixed(source, "cpu_list_add", "b2904201ded821a98def9b94870749766868552e9e83f49df6a1217513ddc257")
    common = uncomment((root / "hw/ia64/ia64_common.c").read_text(encoding="utf-8"))
    fixed(common, "ia64_machine_create_cpus",
          "a2d951f7fc635ee05bc796ac6c5f2e57144de8e6c79a8b7e9f79a38504370f7d")
    vpc = uncomment((root / "hw/ia64/ia64_vpc.c").read_text(encoding="utf-8"))
    fixed(vpc, "ia64_vpc_get_hotplug_handler",
          "2cffc6ea5f27e8dfda05b7ab77951e8cbbc5204c8138f9b4da6514837a2dbf47")
    abi = (root / "include/hw/ia64/ia64_vpc_abi.h").read_text(encoding="utf-8")
    vpc_max = int(get_match(r"^#define IA64_VPC_MAX_CPUS\s+(\d+)U$", abi, "VPC CPU limit")[1])
    caps = []
    for board in (root / "hw/ia64").glob("*.c"):
        body = uncomment(board.read_text(encoding="utf-8"))
        caps.extend(re.findall(r"\bmc->max_cpus\s*=\s*([^;]+);", body))
    if not caps or any(not 0 < (vpc_max if cap == "IA64_VPC_MAX_CPUS" else int(cap)) <= 64
                       for cap in caps):
        raise ValueError("IA-64 machine may exceed the PAL fixed-address domain")
    versions = sorted({int(value, 16)
                       for value in re.findall(r"\bpal_version\s*=\s*(0x[0-9a-fA-F]+)ULL", models)})
    if not versions:
        raise ValueError("No documented PAL version declarations")
    text = (HERE / "PalModelNumbers.lean.inc").read_text(encoding="utf-8")
    return (text.replace("@PAL_VERSIONS@", str(versions))
            .replace("@PROCEDURES@", "\n".join(procedures)) + copy_info(pal, dispatch))
