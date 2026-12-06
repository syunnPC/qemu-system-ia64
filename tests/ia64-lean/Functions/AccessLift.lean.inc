/- SPDX-License-Identifier: GPL-2.0-or-later -/

def cDahrRead (file : RegisterFile) (index : Word) : Word := file (index &&& 7).toNat &&& 0x7ff

def cDahrWrite (file : RegisterFile) (index : BitVec 32) (value : Word) (reg : Nat) : Word :=
  if (index &&& 7).toNat = reg then value &&& 0x7ff else file reg

def cRrRead (file : RegisterFile) (address : Word) : Word :=
  let n := ((address >>> (61 : Word)) &&& 7).truncate 32
  if n < 8 then file n.toNat else 0

def cMsrRead (file : RegisterFile) (index : Word) : Word :=
  if index < @IA64_MSR_COUNT@ then file index.toNat else 0

def cMsrWrite (file : RegisterFile) (index : Word) (value : Word) (reg : Nat) : Word :=
  if index < @IA64_MSR_COUNT@ then
    if index.toNat = reg then value else file reg
  else file reg

def cDebugRead (limit : BitVec 32) (file : RegisterFile) (index : BitVec 32) : Word :=
  let n := index &&& 255
  if limit ≤ n then 0 else file n.toNat

def cDebugWrite (limit : BitVec 32) (reserved : Word) (file : RegisterFile)
    (index : BitVec 32) (value : Word) (reg : Nat) : Word :=
  let n := index &&& 255
  if n < limit then
    let saved := if (n &&& 1) ≠ 0 then value &&& ~~~reserved else value
    if n.toNat = reg then saved else file reg
  else file reg

def cDbrRead := cDebugRead ((@IA64_DBR_IMPLEMENTED_COUNT@).truncate 32)

def cIbrRead := cDebugRead ((@IA64_IBR_IMPLEMENTED_COUNT@).truncate 32)

def cDbrWrite := cDebugWrite ((@IA64_DBR_IMPLEMENTED_COUNT@).truncate 32) ((3 : Word) <<< 60)

def cIbrWrite := cDebugWrite ((@IA64_IBR_IMPLEMENTED_COUNT@).truncate 32) ((7 : Word) <<< 60)

def cDahrReset (file : RegisterFile) (reg : Nat) : Word :=
  if reg ≤ 7 then 0 else file reg

def cPkrRead (file : RegisterFile) (index : BitVec 32) : Word :=
  if index.zeroExtend 64 < @IA64_PKR_COUNT@ then file index.toNat else 0

def cPkrIndexedRead (file : RegisterFile) (index : Word) : Word :=
  let i := index &&& 255
  if i < @IA64_PKR_COUNT@ then file i.toNat else 0

def cCpuidRead (version features index : Word) : Word :=
  match (index &&& 255).toNat with
  | 0 => @IA64_CPUID_VENDOR0@
  | 1 => @IA64_CPUID_VENDOR1@
  | 2 => @IA64_CPUID_SERIAL@
  | 3 => version
  | 4 => features
  | _ => 0
