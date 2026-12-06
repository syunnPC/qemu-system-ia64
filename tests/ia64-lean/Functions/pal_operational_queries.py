# SPDX-License-Identifier: GPL-2.0-or-later
"""Source bindings for PAL prefetch visibility and machine-check log reset."""

from pathlib import Path
import re

from Decode.check import get_match, uncomment
from Functions.source import PAL, compact
from SlotControl.reify import fixed, function

HERE = Path(__file__).resolve().parent
SOURCES = {
    PAL: {
        "pal_prefetch_vis": "da37674f6c17eec0e49de9879aa29e05d0bd88ce8010a560211191c576756e2a",
        "pal_mc_clear_log": "d859bfb1bad356e9f4ba69f9869287ad96b9ad6d7b237092789e87410946179b",
        "pal_mc_error_info": "a642cf38b0d774fba7c87a89e12f663bcbd626a4b3d46025c70523d2fbf943ad",
        "pal_mc_dynamic_state": "f4fc0b7be42b75fa18a9a866111a2a94f8023e9fe4ce38d53008cca6cbcfa7e2",
    },
    "target/ia64/translate/gen-memory.c": {
        "ia64_gen_lfetch": "32661f619569e6176e2fa4942a42baa5cc3c3862a0db55116383367e9736c9ea",
    },
    "target/ia64/arch/mmu.c": {
        "ia64_mmu_lfetch_fault": "84d408cfeaf2e453e49c874041a453735d8bdd3a107e1457268b521d1a4d4014",
    },
    "target/ia64/helper/helper-mmu.c": {
        "helper_lfetch_fault": "f7965d702bf7b3cfbd6a808dc0c35fe4a3bb1b058922851c9474e320a55866f4",
    },
    "target/ia64/arch/ras.c": {
        "ia64_cpu_record_machine_check_work": "1f524bb3c355329851d869391a517d6bd78a8ff8c2cf3ca2325093db476b6650",
    },
}


def generate(root):
    source = {name: uncomment((root / name).read_text(encoding="utf-8")) for name in SOURCES}
    for path, functions in SOURCES.items():
        for method, digest in functions.items():
            fixed(source[path], method, digest)
    pal = source[PAL]
    dispatch = compact(function(pal, "ia64_pal_dispatch"))
    for procedure, selector, method in (
        ("PREFETCH_VIS", "0x0029", "pal_prefetch_vis"),
        ("MC_CLEAR_LOG", "0x0015", "pal_mc_clear_log"),
    ):
        get_match(rf"^#define PAL_{procedure}\s+{selector}$", pal, "PAL selector")
        if f"casePAL_{procedure}:{method}(env);break;" not in dispatch:
            raise ValueError(f"Unexpected PAL dispatch for {procedure}")
    get_match(r"^#define PAL_PREFETCH_VIS_OK\s+1$", pal, "Local prefetch completion status")
    memory = compact(function(source["target/ia64/translate/gen-memory.c"], "ia64_gen_memory"))
    if "caseIA64_OP_LFETCH:caseIA64_OP_LFETCH_COUNT:caseIA64_OP_LFETCH_FAULT:ia64_gen_lfetch(insn);break;" not in memory:
        raise ValueError("Changed TCG hint dispatch")
    return ((HERE / "PalOperationalQueries.lean.inc").read_text(encoding="utf-8")
            + page_geometry(root, dispatch))


def page_geometry(root, dispatch):
    pal = uncomment((root / PAL).read_text(encoding="utf-8"))
    get_match(r"^#define PAL_VM_PAGE_SIZE\s+0x0022$", pal, "PAL page-size selector")
    if "casePAL_VM_PAGE_SIZE:pal_vm_page_size(env);break;" not in dispatch:
        raise ValueError("Unexpected PAL page-size dispatch")
    fixed(pal, "pal_vm_page_size", "4ad82eeb3438d7a4b5d09ce226f393cdd37f0299a7e21a46075fa4c3333111c7")
    field_checks = {
        "target/ia64/arch/mmu.c": {
            "ia64_mmu_ptr_purge": "6a0abb30fd13cd05e592b95b09fc70986a1995659f37d14b0a02304bfd39bf79",
            "ia64_gr_page_size": "607367025c448ea095df1663879e988ebf29733fdc576645d63b849ccea9cb5e",
            "ia64_page_size_from_shift": "42c4389926b3d9fe92a39b9bab7934b3824fa073a6d45bd50911883878bbaba3",
            "ia64_translation_insert_fields_valid": "0397e83f1a9aace9584226068c3695eb25f33059a52ead001eedcab44b726a36",
            "ia64_vhpt_itir_valid": "f22ecba53156fbb2c82ffe2d6812e147a070d5a94a00d704c8b04587e2a33426",
        },
        "target/ia64/helper/helper-mmu.c": {
            "helper_ptr_purge": "c525418315b4c816ca04ac01ef8289be329a20d804e85e4e37dbd24a4d9be8b2",
        },
        "target/ia64/arch/system.c": {
            "ia64_system_validate_rr_value": "5dbb1b62e60000910e4ed5a2448fa2caf67b71b2ab8e655127dadb47dfee9d23",
        },
        "target/ia64/cpu.h": {
            "ia64_cpu_page_size_mask": "f6c562eae409381dc8bc808a49aa02bb2cbdcf934182548f40cf31843eef7775",
            "ia64_cpu_purge_page_size_mask": "9c48b8049f10efadab545a59deb7ce0cc02d6c1fcd3d32bf559ee7d635df24d4",
            "ia64_page_shift_insertable": "4f13686bc556e5b4807fa921b5036ea0991a4bc425445a4d2ebdf33d2394911d",
        },
    }
    for path, checks in field_checks.items():
        source = uncomment((root / path).read_text(encoding="utf-8"))
        for name, digest in checks.items():
            fixed(source, name, digest)
    # Class initialization copies the masks verbatim; variant initializers
    # preserve the inherited page masks (also checked in pal_queries).
    models = uncomment((root / "target/ia64/cpu.c").read_text(encoding="utf-8"))
    header = uncomment((root / "target/ia64/cpu.h").read_text(encoding="utf-8"))
    get_match(r"^#define IA64_ITIR_PS_SHIFT\s+2$", header, "ITIR page-size bit position")
    get_match(r"^#define IA64_ITIR_PS_MASK\s+0x3f$", header, "ITIR page-size field width")
    header = header.replace("\\\n", "")
    later = get_match(r"^#define IA64_INSERTABLE_PAGE_SIZE_MASK\s+([^\n]+)",
                      header, "later-model insertable mask")[1]
    get_match(r"^#define IA64_PURGEABLE_PAGE_SIZE_MASK\s+IA64_INSERTABLE_PAGE_SIZE_MASK$",
              header, "later-model purge mask")
    merced = get_match(r"static const IA64CPUModelDef ia64_cpu_model_merced = \{(.*?)\n\};",
                       models, "Merced page geometry")[1]
    for model in ("madison", "montecito"):
        body = get_match(rf"static const IA64CPUModelDef ia64_cpu_model_{model} = \{{(.*?)\n\}};",
                         models, f"{model} page geometry")[1]
        for field in ("insertable", "purgeable"):
            get_match(rf"\.{field}_page_size_mask\s*=\s*IA64_{field.upper()}_PAGE_SIZE_MASK,",
                      body, f"{model} {field} mask")

    def mask(expression):
        shifts = re.findall(r"\(1ULL << (\d+)\)", expression)
        residue = re.sub(r"\(1ULL << \d+\)", "", expression)
        if not shifts or re.search(r"[^\s()|]", residue) or len(set(shifts)) != len(shifts):
            raise ValueError("Unsupported page-size mask expression")
        return sum(1 << int(shift) for shift in shifts)

    numbers = {
        f"MERCED_{name}": mask(get_match(rf"\.{field}_page_size_mask\s*=\s*([^,]+),",
                                        merced, f"Merced {field} mask")[1])
        for name, field in (("INSERT", "insertable"), ("PURGE", "purgeable"))
    }
    numbers.update({"LATER_INSERT": mask(later), "LATER_PURGE": mask(later)})
    text = (HERE / "PalPageGeometry.lean.inc").read_text(encoding="utf-8")
    for name, number in numbers.items():
        text = text.replace(f"@{name}@", str(number))
    return text
