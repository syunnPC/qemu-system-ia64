/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

def highByte (width : BitVec 2) (reg : BitVec 3) : Bool :=
  width == 0 && reg.getLsbD 2

def registerIndex (width : BitVec 2) (reg : BitVec 3) : BitVec 3 :=
  if highByte width reg then 0#1 ++ reg.extractLsb' 0 2 else reg

def registerValue (width : BitVec 2) (reg : BitVec 3) (cell : BitVec 64) : BitVec 64 :=
  if width = 0 then
    (if highByte width reg then cell.extractLsb' 8 8 else cell.extractLsb' 0 8).setWidth 64
  else if width = 1 then (cell.extractLsb' 0 16).setWidth 64
  else (cell.extractLsb' 0 32).setWidth 64

def writeRegister (width : BitVec 2) (reg : BitVec 3) (cell value : BitVec 64) : BitVec 64 :=
  if highByte width reg then cell.extractLsb' 16 48 ++ value.extractLsb' 0 8 ++ cell.extractLsb' 0 8
  else if width = 0 then cell.extractLsb' 8 56 ++ value.extractLsb' 0 8
  else if width = 1 then cell.extractLsb' 16 48 ++ value.extractLsb' 0 16
  else (value.extractLsb' 0 32).setWidth 64

def immediateValue (width : BitVec 2) (bytes : BitVec 32) : BitVec 64 :=
  if width = 0 then (bytes.extractLsb' 0 8).signExtend 64
  else if width = 1 then (bytes.extractLsb' 0 16).signExtend 64
  else bytes.signExtend 64

theorem registerIndex_matches (width : BitVec 2) (reg : BitVec 3) :
    (cRegisterIndex width reg).setWidth 3 = registerIndex width reg := by
  dsimp only [cRegisterIndex, registerIndex, highByte]
  bv_decide

theorem registerRead_matches (width : BitVec 2) (reg : BitVec 3) (cell : BitVec 64) :
    registerValue width 0 (cRegisterRead width reg cell) = registerValue width reg cell := by
  dsimp only [cRegisterRead, registerValue, highByte]
  bv_decide

theorem registerWrite_matches (width : BitVec 2) (reg : BitVec 3) (cell value : BitVec 64) :
    cRegisterWrite width reg cell value = writeRegister width reg cell value := by
  dsimp only [cRegisterWrite, writeRegister, highByte]
  bv_decide

theorem immediate_matches (width : BitVec 2) (bytes : BitVec 32) (supported : width < 3) :
    cImmediate width bytes = immediateValue width bytes := by
  dsimp only [cImmediate, immediateValue]
  bv_decide

#print axioms registerIndex_matches
#print axioms registerRead_matches
#print axioms registerWrite_matches
#print axioms immediate_matches

def modRMOperands (modrm : BitVec 8) : BitVec 32 :=
  0#21 ++ modrm.extractLsb' 3 3 ++
    (if modrm.extractLsb' 6 2 = 3 then (modrm.extractLsb' 0 3).setWidth 8 else 0xff)

theorem modRMOperands_matches (modrm : BitVec 8) :
    cModRMOperands modrm = modRMOperands modrm := by
  dsimp only [cModRMOperands, modRMOperands]
  bv_decide

#print axioms modRMOperands_matches

end IA64.IA32Logic
