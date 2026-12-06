/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FullDecodeImplementation
open FullDecodeSpec
set_option exponentiation.threshold 512

def sdmLongBranchForm (call : Bool) (raw : Slot) : Bool :=
  if call then raw.extractLsb' 37 4 == 13
  else raw.extractLsb' 37 4 == 12 && raw.extractLsb' 6 3 == 0

def sdmLongDisp (l x : Slot) : Word :=
  x.extractLsb' 36 1 ++ l.extractLsb' 2 39 ++ x.extractLsb' 13 20 ++ 0#4

def sdmLongHints (x : Slot) : BitVec 4 :=
  x.extractLsb' 33 2 ++ x.extractLsb' 12 1 ++ x.extractLsb' 35 1

def sdmLongBranchAt (call : Bool) (low high : Word) (index : BitVec 2) : Bool :=
  (templateBits low == 4 || templateBits low == 5) && (index == 1) &&
    sdmLongBranchForm call (slotBits low high 2)

def sdmLongBranchRecord (call : Bool) (l x : Slot) (address : Word) : Observation :=
  let link : BitVec 8 := if call then (x.extractLsb' 6 3).zeroExtend 8 else 0
  sdmRowRecord xUnit x address 1 ((x.extractLsb' 0 6).zeroExtend 8) 0 0 0
    (0#16 ++ link ++ 0#24) (sdmLongDisp l x) 2

def sdmLongBranchBundle (call : Bool) (low high address : Word) (index : BitVec 2) : Observation :=
  if sdmLongBranchAt call low high index then
    sdmLongBranchRecord call (slotBits low high 1) (slotBits low high 2) address
  else 0

def SdmLongBranchContract (call : Bool) (decode : FormDecoder)
    (completion : Word → Word → Word → BitVec 2 → BitVec 2)
    (stop : Word → Word → Word → BitVec 2 → Bool)
    (request : Word → Word → Word → BitVec 2 → Word → Bool → Option (Word × Slot × BitVec 8))
    (target : Observation → Word) (hints : Observation → BitVec 4) : Prop :=
  ∀ low high address index,
    let l := slotBits low high 1
    let x := slotBits low high 2
    decode low high address index = sdmLongBranchBundle call low high address index ∧
    (sdmLongBranchAt call low high index = true →
      decode low high address 2 = 0 ∧ completion low high address index = 2 ∧
      stop low high address index = (templateBits low == 5) ∧
      target (decode low high address index) = address + sdmLongDisp l x ∧
      hints (decode low high address index) = sdmLongHints x) ∧
    (∀ cpuid4 qualifies, templateBits low = 5 →
      request low high address index cpuid4 qualifies =
        if sdmLongBranchAt call low high index && !cpuid4.getLsbD 0
        then some (address, x, 1) else none)

private def sdmLongForm (call : Bool) : LongForm := if call then .brlCall else .brlCond

private theorem sdmLongBranchAt_matches (call : Bool) (low high : Word) (index : BitVec 2) :
    sdmLongBranchAt call low high index = true ↔
      longBundleEncoding (sdmLongForm call) low high index := by
  generalize templateBits low = code
  generalize slotBits low high 2 = x
  cases call <;>
    dsimp only [sdmLongBranchAt, sdmLongBranchForm, sdmLongForm, longBundleEncoding,
      longEncoding, mlx] <;> bv_decide

private theorem sdmLongBranchRecord_matches (call : Bool) (l x : Slot) (address : Word) :
    sdmLongBranchRecord call l x address = longRecord lUnit xUnit (sdmLongForm call) l x address := by
  cases call <;>
    dsimp only [sdmLongBranchRecord, sdmLongForm, sdmLongDisp, sdmRowRecord, longRecord,
      longReg, longLink, longImm] <;> bv_decide

private theorem sdmLongBranchBundle_matches (call : Bool) (low high address : Word) (index : BitVec 2) :
    sdmLongBranchBundle call low high address index =
      aLongBundle lUnit xUnit (sdmLongForm call) low high address index := by
  simp only [sdmLongBranchBundle, aLongBundle, sdmLongBranchAt_matches, sdmLongBranchRecord_matches]

theorem sdmLongBranchOfBundle (call : Bool) (decode : FormDecoder) (completion stop request target hints)
    (contract : LongBranchContract lUnit xUnit (sdmLongForm call)
      decode completion stop request target hints) :
    SdmLongBranchContract call decode completion stop request target hints := by
  intro low high address index
  refine ⟨(contract.1 low high address index).1.trans (sdmLongBranchBundle_matches _ _ _ _ _).symm,
    ?_, ?_⟩
  · intro admitted
    have encoded := (sdmLongBranchAt_matches _ _ _ _).mp admitted
    obtain ⟨_, absent, complete, endStop⟩ := contract.2.1 low high address index encoded
    obtain ⟨jump, hint⟩ := contract.2.2.1 low high address index encoded
    exact ⟨absent, complete, endStop, jump, hint⟩
  · intro cpuid4 qualifies endStop
    rw [contract.2.2.2 low high address index cpuid4 qualifies endStop]
    have guard :
        ((sdmLongBranchAt call low high index && !cpuid4.getLsbD 0) = true) ↔
          (longBundleEncoding (sdmLongForm call) low high index ∧ cpuid4.getLsbD 0 = false) := by
      simp only [Bool.and_eq_true, Bool.not_eq_true', sdmLongBranchAt_matches]
    simp only [guard]

theorem sdm_brl_brl_btype_bwh_ph_dh_X3_1 :
    SdmLongBranchContract false bundleBRL_COND cLongCompletion cLongStop
      lbRequestBRL_COND cLongBranchTarget cLongBranchHints :=
  sdmLongBranchOfBundle false _ _ _ _ _ _ BRL_COND_withFeature

theorem sdm_brl_brl_btype_bwh_ph_dh_X4_2 :
    SdmLongBranchContract true bundleBRL_CALL cLongCompletion cLongStop
      lbRequestBRL_CALL cLongBranchTarget cLongBranchHints :=
  sdmLongBranchOfBundle true _ _ _ _ _ _ BRL_CALL_withFeature

def sdmLongUnconditional (decoded : Observation) : Bool :=
  decoded.extractLsb' 218 8 == 0 && decoded.extractLsb' 331 2 == 0

def sdmLongPseudo (low high address : Word) (index : BitVec 2) : Observation :=
  let x := slotBits low high 2
  if sdmLongBranchAt false low high index && (x.extractLsb' 0 6 == 0) &&
      (x.extractLsb' 33 2 == 0) then
    sdmLongBranchRecord false (slotBits low high 1) x address
  else 0

private theorem sdmLongUnconditional_matches (l x : Slot) (address : Word) :
    sdmLongUnconditional (sdmLongBranchRecord false l x address) =
      ((x.extractLsb' 0 6 == 0) && (x.extractLsb' 33 2 == 0)) := by
  dsimp only [sdmLongUnconditional, sdmLongBranchRecord, sdmRowRecord, sdmLongDisp]
  bv_decide

theorem sdm_brl_brl_ph_dh_pseudo_op_3 (low high address : Word) (index : BitVec 2) :
    sdmRowView bundleBRL_COND sdmLongUnconditional low high address index =
      sdmLongPseudo low high address index := by
  rw [sdmRowView, (sdm_brl_brl_btype_bwh_ph_dh_X3_1 low high address index).1]
  unfold sdmLongPseudo sdmLongBranchBundle
  cases admits : sdmLongBranchAt false low high index
  · simp only [admits, Bool.false_and, Bool.false_eq_true, ite_false]
    split <;> rfl
  · simp only [admits, Bool.true_and, ite_true, sdmLongUnconditional_matches]

end FullDecodeImplementation
