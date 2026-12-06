/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace MovePredicatesFamily

open FullDecodeSpec FullDecodeImplementation
open IA64Add (Joined Context EntryFacts)
open NativePredicateRead (RenameBase)

-- Intel SDM Vol. 3 p. 3:184. The three instruction forms share PR0's
-- fixed value and the physical ordering of the exposed rotating window.
def RotatingPublication : Prop :=
open NativeRegisterEmission in
∀ (low high ip : BitVec 64) (index : BitVec 2) (flags : Flags)
  (host : IA64HelperEmitters.Host) (options : GenericOptions),
  let actual := ((cI24BundleIR low high ip index flags).map (linear cI24SuppressionMask)).bind
    (publish (cLower host options) 0)
  let expected := ((sdmI24BundleIR low high ip index flags).map (linear 0x28e000000000)).bind
    (publish (lower options) 0)
  actual = expected ∧ (NativePredicateRotate.sdmEncoding low high index → actual.isSome = true)

def ReadCorrect : Prop :=
  ∀ (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
      (facts : IA64Tcg.Facts) (c : Context),
    let actual := NativePredicateRead.projected (bundleMOV_PRGR low high ip index)
    NativePredicateRead.sdmEncoding low high index →
    IA64Tcg.Sound s.data actual facts →
    EntryFacts s actual {c with stopAfter := cStop (templateBits low) index} →
    NativePredicateRead.emittedBundle low high ip index s facts c =
      NativePredicateRead.sdmBundle low high ip index s c

def WriteCorrect : Prop :=
  ∀ (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
      (facts : IA64Tcg.Facts) (c : Context),
    let actual := NativePredicateWrite.projected (bundleMOV_GRPR low high ip index)
    NativePredicateWrite.sdmEncoding low high index →
    NativeRegisterWrite.sourceDefined s.data actual →
    IA64Tcg.Sound s.data actual facts →
    EntryFacts s actual {c with stopAfter := cStop (templateBits low) index} →
    NativePredicateWrite.emittedBundle low high ip index s facts c =
      NativePredicateWrite.sdmBundle low high ip index s c

def RotatingCorrect : Prop :=
  ∀ (low high ip : Word) (index : BitVec 2) (s : Joined RenameBase)
      (facts : IA64Tcg.Facts) (c : Context),
    let actual := NativePredicateRotate.projected (bundleMOV_PR_ROT_IMM low high ip index)
    NativePredicateRotate.sdmEncoding low high index →
    IA64Tcg.Sound s.data actual facts →
    EntryFacts s actual {c with stopAfter := cStop (templateBits low) index} →
    NativePredicateRotate.emittedBundle low high ip index s facts c =
      NativePredicateRotate.sdmBundle low high ip index s c

def Family : Prop :=
  NativePredicateRead.sdmEncoding 0#64 0xcc000020000000#64 2 ∧
  NativePredicateWrite.sdmEncoding 0#64 0x300001000000000#64 2 ∧
  NativePredicateRotate.sdmEncoding 0#64 0x200000020000000#64 2 ∧
  NativeTransferEmission.Contract .fromPredicate ∧
  NativeTransferEmission.Contract .toPredicate ∧ RotatingPublication ∧
  ReadCorrect ∧ WriteCorrect ∧ RotatingCorrect

theorem family : Family := by
  refine ⟨?_, ?_, ?_, NativeTransferEmission.fromPredicatePublication,
    NativeTransferEmission.toPredicatePublication, NativeRegisterEmission.i24SlotGenericPublication,
    NativePredicateRead.bundle_matches, NativePredicateWrite.bundle_matches,
    NativePredicateRotate.bundle_matches⟩
  · unfold NativePredicateRead.sdmEncoding
    decide
  · unfold NativePredicateWrite.sdmEncoding
    decide
  · unfold NativePredicateRotate.sdmEncoding
    decide

end MovePredicatesFamily
