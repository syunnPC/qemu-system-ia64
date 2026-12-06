/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.System

-- Intel SDM Vol. 2 §6.12 defines the processor-reset CFM and physical BOF.
structure RseEntry where
  sof : Word
  sol : Word
  sor : Word
  rrbGr : Word
  rrbFr : Word
  rrbPr : Word
  bol : Word
  dirty : Word
  dirtyNat : Word
  clean : Word
  cleanNat : Word
  invalid : Word
  deriving DecidableEq

def architecturalRseEntry : RseEntry :=
  ⟨96, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0⟩

def firmwareRseEntry : RseEntry :=
  ⟨0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 96⟩

-- Intel SDM Vol. 1 §3.1.11 and Vol. 3 mov indirect (M43).
def cpuidIndex (reg : Word) : BitVec 8 := reg.extractLsb' 0 8

def cpuidInRange (reg version : Word) : Bool :=
  cpuidIndex reg ≤ cpuidIndex version

def intelCpuid (reg serial version features : Word) : Word :=
  let index := cpuidIndex reg
  if index = 0 then 0x49656e69756e6547
  else if index = 1 then 0x000000006c65746e
  else if index = 2 then serial
  else if index = 3 then version
  else features

end IA64.System
