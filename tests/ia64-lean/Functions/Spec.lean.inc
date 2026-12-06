/- SPDX-License-Identifier: GPL-2.0-or-later -/
import Std.Tactic.BVDecide

set_option warningAsError true

namespace FunctionSpec

abbrev Word := BitVec 64
abbrev Byte := BitVec 8

-- SDM Vol. 2 register formats and address translation, and Vol. 1 bundle layout.
def lid (id eid : Byte) : Word := (id ++ eid ++ (0 : BitVec 16)).zeroExtend 64
def rid (rr : Word) : BitVec 32 := (rr.extractLsb' 8 24).zeroExtend 32
def physicalPayload (address : Word) : Word := (address.extractLsb' 0 63).zeroExtend 64
def bundleStart (ip : Word) : Word := ip.extractLsb' 4 60 ++ (0 : BitVec 4)
def currentPrivilege (psr : Word) : Byte := (psr.extractLsb' 32 2).zeroExtend 8
def rsePrivilege (rsc : Word) : Byte := (rsc.extractLsb' 2 2).zeroExtend 8
def memoryAttribute (pte : Word) : Byte := (pte.extractLsb' 2 3).zeroExtend 8
def accessRights (pte : Word) : Byte := (pte.extractLsb' 9 3).zeroExtend 8
def protectionLevel (pte : Word) : Byte := (pte.extractLsb' 7 2).zeroExtend 8
def regionNumber (va : Word) : Byte := (va.extractLsb' 61 3).zeroExtend 8
def vectorAdmissible (vector : Byte) : Bool :=
  (vector.extractLsb' 4 4 != 0) || vector == 2 || vector == 0

-- The model's minimum page size is 4 KiB. ITIR encodes log2(bytes).
def pageBytes (shift : BitVec 6) : Word :=
  (1 : Word) <<< (max 12 shift.toNat)

def itirLogSize (itir : Word) : BitVec 6 :=
  itir.extractLsb' 2 6

-- CFM.SOR expresses groups of eight, with SOF bounded by the 96 stacked GRs.
def validFrameSize (sof sol sor : BitVec 32) : Bool :=
  decide (sol ≤ sof ∧ (sor.extractLsb' 0 29 ++ (0 : BitVec 3)) ≤ sof ∧ sof ≤ 96)

-- A saved frame marker occupies bits 0–37. PFS also stores the six-bit
-- epilog count at 52–57 and the two-bit previous privilege at 62–63.
def savedFrame (marker : BitVec 38) (epilog psr : Word) : Word :=
  psr.extractLsb' 32 2 ++ (0 : BitVec 4) ++ epilog.extractLsb' 0 6 ++
    (0 : BitVec 14) ++ marker

-- Interpret every backing CFM byte, including out-of-format bits.
-- The overlapping high bits are unioned at the field boundaries.
def savedFrameBytes (sof sol sor gr fr pr : Byte) (ec psr : Word) : Word :=
  let marker := (pr ++ (0 : BitVec 32)).zeroExtend 64 |||
    (fr ++ (0 : BitVec 25)).zeroExtend 64 |||
    (gr ++ (0 : BitVec 18)).zeroExtend 64 |||
    (sor ++ (0 : BitVec 14)).zeroExtend 64 |||
    (sol ++ (0 : BitVec 7)).zeroExtend 64 |||
    sof.zeroExtend 64
  savedFrame 0 ec psr ||| marker

def present (pte : Word) : Bool := pte.getLsbD 0

-- SDM Vol. 2, Table 4-4; permission bits are read, write, execute.
def rightsTable : Array (Array (Array Byte)) := #[
  #[#[1,0,0,0], #[1,1,0,0], #[1,1,1,0], #[1,1,1,1]],
  #[#[5,0,0,0], #[5,5,0,0], #[5,5,5,0], #[5,5,5,5]],
  #[#[3,0,0,0], #[3,3,0,0], #[3,3,3,0], #[3,3,3,3]],
  #[#[7,0,0,0], #[7,7,0,0], #[7,7,7,0], #[7,7,7,7]],
  #[#[3,0,0,0], #[3,1,0,0], #[3,3,1,0], #[3,3,3,1]],
  #[#[7,0,0,0], #[7,5,0,0], #[7,5,5,0], #[7,5,5,5]],
  #[#[3,0,0,0], #[3,7,0,0], #[3,3,7,0], #[3,3,3,7]],
  #[#[5,4,4,4], #[5,4,4,4], #[5,4,4,4], #[5,4,4,4]]
]

def permissions (ar : BitVec 3) (pl cpl : BitVec 2) : Byte :=
  rightsTable[ar.toNat]![pl.toNat]![cpl.toNat]!

def effectivePerm (ar pl cpl : Byte) : Byte :=
  if pl < 4 ∧ cpl < 4 then permissions (ar.truncate 3) (pl.truncate 2) (cpl.truncate 2)
  else 0

def ptePerm (pte : Word) (cpl : Byte) : Byte :=
  if present pte then effectivePerm (accessRights pte) (protectionLevel pte) cpl else 0

end FunctionSpec

namespace FunctionSpec

-- A probe may request its own privilege or a less privileged level.
def probePrivilege (psr operand : Word) : Byte :=
  let cpl := currentPrivilege psr
  let requested := (operand.extractLsb' 0 2).zeroExtend 8
  if cpl ≤ requested then requested else cpl

def tagMatch (valid : Byte) (size : Word) (entryRid queryRid : BitVec 32)
    (entryVa queryVa mask : Word) : Bool :=
  decide (0 < valid ∧ 0 < size ∧ entryRid = queryRid ∧
    entryVa &&& mask = queryVa &&& mask)

def vpnMask (size : Word) : Word :=
  ((0 : BitVec 3) ++ ~~~((size - 1).extractLsb' 0 61))

def pageBase (address size : Word) : Word :=
  ((0 : BitVec 3) ++ (address.extractLsb' 0 61 &&& (vpnMask size).extractLsb' 0 61))

-- Each metadata bit represents one register within a 64-register bank.
def bankTag (reg : BitVec 32) : Word :=
  (1 : Word) <<< (reg.extractLsb' 0 6).zeroExtend 64

def tagged (tags : BitVec 128) (reg : BitVec 32) : Bool :=
  decide (2 ≤ reg ∧ reg < 128) && (tags >>> reg.zeroExtend 128).getLsbD 0

def recordFpWrite (psr : Word) (live : Bool) (reg : BitVec 32) : Word × Bool :=
  if 32 ≤ reg then (psr ||| 32, true)
  else if 2 ≤ reg then (psr ||| 16, live)
  else (psr, live)

end FunctionSpec
