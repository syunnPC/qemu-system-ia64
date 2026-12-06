/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

abbrev RegisterFile := Nat → Word

def localityRead (file : RegisterFile) (index : Word) : Word :=
  (file (index.extractLsb' 0 3).toNat).extractLsb' 0 11 |>.zeroExtend 64

def localityWrite (file : RegisterFile) (index : BitVec 32) (value : Word) (reg : Nat) : Word :=
  if reg = (index.extractLsb' 0 3).toNat then (value.extractLsb' 0 11).zeroExtend 64
  else file reg

def regionRead (file : RegisterFile) (address : Word) : Word :=
  file (address.extractLsb' 61 3).toNat

-- This QEMU model provides 1024 opaque model-specific register cells.
def msrRead (file : RegisterFile) (index : Word) : Word :=
  if index.toNat < 1024 then file index.toNat else 0

def msrWrite (file : RegisterFile) (index : Word) (value : Word) (reg : Nat) : Word :=
  if reg = index.toNat ∧ reg < 1024 then value else file reg

-- Breakpoint register numbers are the low byte; the first four pairs
-- are implemented. Address registers store the entire word.
def debugRead (file : RegisterFile) (index : BitVec 32) : Word :=
  let n := (index.extractLsb' 0 8).toNat
  if n < 8 then file n else 0

def debugWriteValue (instruction : Bool) (control : Word) : Word :=
  if instruction then (control.extractLsb' 63 1) ++ (0 : BitVec 3) ++ control.extractLsb' 0 60
  else control.extractLsb' 62 2 ++ (0 : BitVec 2) ++ control.extractLsb' 0 60

def debugWrite (instruction : Bool) (file : RegisterFile) (index : BitVec 32)
    (value : Word) (reg : Nat) : Word :=
  let n := (index.extractLsb' 0 8).toNat
  if reg = n ∧ reg < 8 then
    if reg % 2 = 0 then value else debugWriteValue instruction value
  else file reg

def localityReset (file : RegisterFile) (reg : Nat) : Word :=
  if reg < 8 then 0 else file reg

def readProtectionKey (file : RegisterFile) (index : Nat) : Word :=
  if index < 16 then file index else 0

def readIndexedKey (file : RegisterFile) (index : Word) : Word :=
  readProtectionKey file (index.extractLsb' 0 8).toNat

-- IA-64 CPUID[0:1] packs the little-endian ASCII vendor string; the
-- profile supplies the version and feature values.
private def vendorWord (chars : List Nat) : Word :=
  chars.foldr (fun char rest => (rest <<< (8 : Word)) + BitVec.ofNat 64 char) 0

def cpuidRead (version features index : Word) : Word :=
  match (index.extractLsb' 0 8).toNat with
  | 0 => vendorWord [71, 101, 110, 117, 105, 110, 101, 73]
  | 1 => vendorWord [110, 116, 101, 108]
  | 3 => version
  | 4 => features
  | _ => 0

end FunctionSpec
