/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FpNativePack

open IA64.Floating
open IA64FpNativeLogical (State Outcome cTransition transition)
open IA64FpBitwise (Sources)
open FullDecodeSpec FullDecodeImplementation

def encoding (low high : BitVec 64) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.f9 0 0x28) low high index

def Publication : Prop :=
open IA64FpPublication FullDecodeImplementation FullDecodeSpec in
∀ (s : IA64Slot.State) (o : IA64Alu.AluSlotOptions) (f : Cache)
  (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions)
  (site : Nat) (low high ip : BitVec 64) (index : BitVec 2),
  cBundlePublished s o f host abi exit site .FPACK low high ip index =
    expectedBundlePublished s o f abi exit site .FPACK low high ip index ∧
  (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm .FPACK) low high index →
    (cBundlePublished s o f host abi exit site .FPACK low high ip index).isSome = true)

def cPack (a b : Source) : Register :=
  if cIsNaT a ∨ cIsNaT b then cSpillResult (cSpill cNatRegister)
  else cIntegerRegister (cStore32 (fill (cReadSpill a)) ++ cStore32 (fill (cReadSpill b)))

def pack (a b : Register) : Register :=
  if a = natVal ∨ b = natVal then natVal
  else integerRegister (store32 a ++ store32 b)

theorem resultMatches (a b : Source) (ha : canonicalSource a) (hb : canonicalSource b) :
    cPack a b = pack (sourceValue a) (sourceValue b) := by
  unfold cPack pack
  simp only [cIsNaT_matches _ ha, cIsNaT_matches _ hb, cReadSpill_matches,
    fillSpill, storeSingle, cInteger_matches]
  split
  · rw [cSpillResult_matches, cNaT_matches, spillBits, fillSpill]
  · rfl

def Exec : Prop :=
  ∀ (i : Sources) (s : State) (qp : Bool) (a b : Source) (enabled disabled : BitVec 2),
    canonicalSource a → canonicalSource b →
    sourceValue a = s.write.fr i.first → sourceValue b = s.write.fr i.second →
    enabled &&& disabled = 0 →
    cTransition i s qp false false (cPack a b) 0 enabled disabled =
      transition i s qp disabled (pack (s.write.fr i.first) (s.write.fr i.second))

theorem execute : Exec := by
  intro i s qp a b enabled disabled ha hb left right banks
  rw [resultMatches a b ha hb, left, right]
  apply IA64FpNativeLogical.transitionMatches _ _ _ _ _ _ _ _ _ banks
  · simp
  · simp

def Family : Prop :=
  encoding 0x182000000000000c#64 0x5010#64 1 ∧ Publication ∧ Exec

theorem family : Family := by
  refine ⟨?_, IA64FpPublication.publish_FPACK, execute⟩
  unfold encoding aBundleEncoding formUnit aEncoding
  decide

end IA64FpNativePack
