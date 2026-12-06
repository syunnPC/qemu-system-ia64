#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the IA-64 IP and general-register values' uint64 migration codec."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))

from Integer.check import compact, function, require, stripped


def read(file):
    return stripped((ROOT / file).read_text(encoding="utf-8"))


def body(source, name):
    return compact(function(source, name))


def full(pattern, text, label):
    match = re.fullmatch(pattern, text)
    require(match is not None, f"Unsupported migration codec source: {label}")
    return match


def check_bindings():
    cpu = compact(read("target/ia64/machine.c"))
    require("VMSTATE_UINT64_ARRAY(env.gr,IA64CPU,IA64_GR_COUNT)," in cpu and
            "VMSTATE_UINT64(env.ip,IA64CPU)," in cpu, "IA-64 VMState fields changed")
    vmstate = compact(read("include/migration/vmstate.h"))
    for ref in (
        "VMSTATE_UINT64(_f,_s)\\VMSTATE_UINT64_V(_f,_s,0)",
        "VMSTATE_UINT64_V(_f,_s,_v)\\VMSTATE_SINGLE(_f,_s,_v,vmstate_info_uint64,uint64_t)",
        "VMSTATE_UINT64_ARRAY(_f,_s,_n)\\VMSTATE_UINT64_ARRAY_V(_f,_s,_n,0)",
        "VMSTATE_UINT64_ARRAY_V(_f,_s,_n,_v)\\"
        "VMSTATE_ARRAY(_f,_s,_n,_v,vmstate_info_uint64,uint64_t)",
    ):
        require(ref in vmstate, "VMState uint64 bindings changed")
    codec = read("migration/vmstate-types.c")
    require('vmstate_info_uint64={.name="uint64",.load=load_uint64,.save=save_uint64,};'
            in compact(codec), "Unexpected uint64 migration codec callbacks")
    for action, function_name in (("load", "get"), ("save", "put")):
        full(rf"uint64_t\*v=pv;qemu_{function_name}_be64s\(f,v\);returntrue;",
             body(codec, f"{action}_uint64"), f"{action}_uint64")
    wrappers = read("include/migration/qemu-file-types.h")
    full(r"qemu_put_be64\(f,\*pv\);", body(wrappers, "qemu_put_be64s"), "put wrapper")
    full(r"\*pv=qemu_get_be64\(f\);", body(wrappers, "qemu_get_be64s"), "get wrapper")


def project():
    source = read("migration/qemu-file.c")
    require("uint8_tbuf[IO_BUF_SIZE];" in compact(source),
            "Migration byte buffer type changed")
    full(r"if\(f->last_error\)\{return;\}f->buf\[f->buf_index\]=v;"
         r"add_buf_to_iovec\(f,1\);",
         body(source, "qemu_put_byte"), "put byte")
    full(r"intresult;result=qemu_peek_byte\(f,0\);qemu_file_skip\(f,1\);returnresult;",
         body(source, "qemu_get_byte"), "get byte")
    require(body(source, "qemu_peek_byte").endswith("returnf->buf[index];"),
            "Successful migration byte read changed")
    put64 = full(r"qemu_put_be32\(f,v>>(\d+)\);qemu_put_be32\(f,v\);",
                 body(source, "qemu_put_be64"), "put uint64")
    put32 = full(r"qemu_put_byte\(f,v>>(\d+)\);qemu_put_byte\(f,v>>(\d+)\);"
                 r"qemu_put_byte\(f,v>>(\d+)\);qemu_put_byte\(f,v\);",
                 body(source, "qemu_put_be32"), "put uint32")
    get64 = full(r"uint64_tv;v=\(uint64_t\)qemu_get_be32\(f\)<<(\d+);"
                 r"v\|=qemu_get_be32\(f\);returnv;",
                 body(source, "qemu_get_be64"), "get uint64")
    get32 = full(r"unsignedintv;v=\(unsignedint\)qemu_get_byte\(f\)<<(\d+);"
                 r"v\|=qemu_get_byte\(f\)<<(\d+);v\|=qemu_get_byte\(f\)<<(\d+);"
                 r"v\|=qemu_get_byte\(f\);returnv;",
                 body(source, "qemu_get_be32"), "get uint32")
    for widths, limit in ((put64.groups(), 64), (put32.groups(), 32),
                          (get64.groups(), 64), (get32.groups(), 32)):
        require(all(0 <= int(shift) < limit for shift in widths),
                "Undefined C shift in migration codec")
    offsets = (*map(int, put32.groups()), 0)
    stored = " ++ ".join(
        f"((x >>> {part}).truncate 32).extractLsb' {shift} 8"
        for part in (int(put64[1]), 0) for shift in offsets)
    shifts = (*map(int, get32.groups()), 0)
    words = [
        " ||| ".join(f"((wire.extractLsb' {(7 - (index + byte)) * 8} 8).zeroExtend 32 <<< {shift})"
                     for byte, shift in enumerate(shifts))
        for index in (0, 4)
    ]
    return f"""
def sourcePut (x : BitVec 64) : BitVec 64 :=
  {stored}

def sourceGet (wire : BitVec 64) : BitVec 64 :=
  let top : BitVec 32 := {words[0]}
  let bottom : BitVec 32 := {words[1]}
  (top.zeroExtend 64 <<< {get64[1]}) ||| bottom.zeroExtend 64
"""


def main():
    check_bindings()
    module = ("import Std.Tactic.BVDecide\n" + project() +
              (HERE / "Proofs.lean.inc").read_text(encoding="utf-8"))
    with tempfile.TemporaryDirectory(prefix="ia64-migration-lean-") as tmp:
        source = Path(tmp) / "Migration.lean"
        source.write_text(module, encoding="utf-8")
        subprocess.run(["lake", "env", "lean", "-DwarningAsError=true", str(source)],
                       cwd=HERE.parent, check=True)
    print("IA-64 migration uint64 scalar and element-wise round trips verified")


if __name__ == "__main__":
    main()
