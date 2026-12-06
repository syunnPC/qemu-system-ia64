/- SPDX-License-Identifier: GPL-2.0-or-later -/

-- SDM Volume 1 Table 6-1 and §6.2.2.1.
theorem integerRegisterMap :
    cEntryCount = 8 ∧ cExitCount = 8 ∧ cGprNames = 0x01234567 ∧
    (∀ i : BitVec 32, i < 8 → cGprIndex i = 8 + i) := by
  refine ⟨by decide, by decide, by decide, ?_⟩
  intro i _
  dsimp only [cGprIndex]
  bv_decide

theorem integerRegisterEntry (raw : BitVec 64) :
    cGprEnter raw = (raw.extractLsb' 0 32).zeroExtend 64 := by
  dsimp only [cGprEnter]
  bv_decide

theorem integerRegisterExit (raw : BitVec 64) :
    cGprLeave raw = (raw.extractLsb' 0 32).signExtend 64 := by
  dsimp only [cGprLeave]
  bv_decide

-- SDM Volume 1 Table 6-1 and Figure 6-4.
theorem selectorRegisters : cdsSelectorIndex = 16 ∧ ccsSelectorIndex = 17 := by decide

theorem selectorEntry (gr : BitVec 64) :
    cdsLoad gr = gr ∧ ccsLoad gr = gr := by
  dsimp only [cdsLoad, ccsLoad]
  bv_decide

def selectors (a b c d : BitVec 32) : BitVec 64 :=
  d.extractLsb' 0 16 ++ c.extractLsb' 0 16 ++ b.extractLsb' 0 16 ++ a.extractLsb' 0 16

theorem selectorExit (a b c d : BitVec 32)
    (widths : a < 65536 ∧ b < 65536 ∧ c < 65536 ∧ d < 65536) :
    cdsStore a b c d = selectors a b c d ∧ ccsStore a b c d = selectors a b c d := by
  dsimp only [cdsStore, ccsStore, selectors]
  bv_decide

-- SDM Volume 1 §6.2.2.2, low 32-bit modular addressing.
theorem ipEntry (ip base : BitVec 64) :
    cIpEnter ip base = ((ip.extractLsb' 0 32) - (base.extractLsb' 0 32)).zeroExtend 64 := by
  dsimp only [cIpEnter]
  bv_decide

theorem ipExit (eip base : BitVec 64) :
    cIpLeave eip base = ((eip.extractLsb' 0 32) + (base.extractLsb' 0 32)).zeroExtend 64 := by
  dsimp only [cIpLeave]
  bv_decide

-- SDM Volume 4 pp. 4:249–250, completed JMPE target and return-address fields.
theorem jmpeIp (displacement base : BitVec 64) :
    cJmpeIp displacement base =
      (((displacement.extractLsb' 0 32 + base.extractLsb' 0 32).extractLsb' 4 28) ++ 0#4).zeroExtend 64 := by
  dsimp only [cJmpeIp]
  bv_decide

theorem jmpeReturn (nextVirtualIp : BitVec 64) :
    cJmpeReturnIndex = 1 ∧
    cJmpeReturn nextVirtualIp = (nextVirtualIp.extractLsb' 0 32).zeroExtend 64 := by
  dsimp only [cJmpeReturnIndex, cJmpeReturn]
  bv_decide

-- SDM Volume 1 Figure 6-1 and Table 6-5.
def architecturalEflag (word : BitVec 32) : BitVec 32 :=
  (word &&& 0x003f7fd5) ||| 2

theorem flagEntry (ar : BitVec 64) :
    cFlagsEnter ar = architecturalEflag (ar.extractLsb' 0 32) := by
  dsimp only [cFlagsEnter, architecturalEflag]
  bv_decide

theorem flagExit (eflags : BitVec 32) :
    cFlagsLeave eflags = architecturalEflag eflags := by
  dsimp only [cFlagsLeave, architecturalEflag]
  bv_decide

theorem flagParts (word : BitVec 32) :
    cFlagArithmetic word = word &&& 0x8d5 ∧
    cFlagDirection word = (if word.getLsbD 10 then 0xffffffff else 1) ∧
    cFlagOrdinary word = word &&& 0xfffff32a := by
  dsimp only [cFlagArithmetic, cFlagDirection, cFlagOrdinary]
  bv_decide

theorem flagBridgeRoundTrip (ar : BitVec 64) :
    let word := cFlagsEnter ar
    cFlagsLeave (cFlagRebuild (cFlagOrdinary word) (cFlagArithmetic word)
      (cFlagDirection word)) = architecturalEflag (ar.extractLsb' 0 32) := by
  dsimp only [cFlagsEnter, cFlagsLeave, cFlagRebuild, cFlagOrdinary, cFlagArithmetic,
              cFlagDirection, architecturalEflag]
  bv_decide

-- SDM Volume 1 Table 6-6, §§6.2.2.5–7.
theorem physicalX87Map :
    cFpCountIn = 8 ∧ cFpCountOut = 8 ∧
    (∀ i : BitVec 32, i < 8 → cX87In i = 8 + i ∧ cX87Out i = 8 + i) := by
  refine ⟨by decide, by decide, ?_⟩
  intro i _
  dsimp only [cX87In, cX87Out]
  bv_decide

theorem x87TopField (fsr : BitVec 64) (status top : BitVec 32) :
    cFpTopIn fsr = (fsr.extractLsb' 11 3).zeroExtend 32 ∧
    cFpTopOut status top = (top.extractLsb' 0 3).zeroExtend 32 := by
  dsimp only [cFpTopIn, cFpTopOut]
  bv_decide

def x87StoredExponent (exp : BitVec 15) : BitVec 17 :=
  if exp = 0 then 0
  else if exp = 0x7fff then 0x1ffff
  else exp.zeroExtend 17 + 0xc000

theorem x87SpillHigh (high : BitVec 16) :
    cX87HighOut high =
      (high.extractLsb' 15 1 ++ x87StoredExponent (high.extractLsb' 0 15)).zeroExtend 64 := by
  dsimp only [cX87HighOut, x87StoredExponent]
  bv_decide

theorem x87HighRoundTrip (high : BitVec 16) :
    cX87HighIn (cX87HighOut high) = high := by
  dsimp only [cX87HighIn, cX87HighOut]
  bv_decide

theorem mmxAliasedMantissa :
    cMmxMantissaOffset = 0 ∧ cX87MantissaOffset = 0 := by decide

theorem physicalXmmMap (i : BitVec 32) (live : i < 8) :
    cXmmIn0 i = 16 + 2 * i ∧ cXmmOut0 i = 16 + 2 * i ∧
    cXmmIn1 i = 17 + 2 * i ∧ cXmmOut1 i = 17 + 2 * i := by
  dsimp only [cXmmIn0, cXmmOut0, cXmmIn1, cXmmOut1]
  bv_decide

theorem xmmSpillHigh : cXmmExponent0 = 0x1003e ∧ cXmmExponent1 = 0x1003e := by decide
