/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FpNativeClass
open IA64.Floating

def encoding (low high : Word) (index : BitVec 2) : Prop :=
  open FullDecodeImplementation FullDecodeSpec in
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit .fClass low high index

def classFields (fields : BitVec 35) (read : BitVec 7 → Source)
    (psr : Word) (enabled : BitVec 32) (pr : Predicates) : ClassFault × Predicates :=
  let reg := fields.extractLsb' 10 7
  cClassExecute (read reg) (fields.extractLsb' 1 9) (fields.extractLsb' 29 6)
    (fields.extractLsb' 23 6) (fields.extractLsb' 17 6) (fields.getLsbD 0) reg psr enabled pr

def architecturalClass (raw : BitVec 41) (fr : BitVec 7 → Register)
    (psr : Word) (pr : Predicates) : ClassFault × Predicates :=
  let reg := raw.extractLsb' 13 7
  fclass (fr reg) (raw.extractLsb' 20 7 ++ raw.extractLsb' 33 2)
    (raw.extractLsb' 0 6) (raw.extractLsb' 6 6) (raw.extractLsb' 27 6)
    (raw.getLsbD 12) reg psr pr

theorem fieldEffects (raw : BitVec 41) (read : BitVec 7 → Source) (fr : BitVec 7 → Register)
    (psr : Word) (enabled : BitVec 32) (pr : Predicates)
    (canonical : canonicalSource (read (raw.extractLsb' 13 7)))
    (view : sourceValue (read (raw.extractLsb' 13 7)) = fr (raw.extractLsb' 13 7))
    (truePred : pr 0 = true)
    (sound : (cClassSet (raw.extractLsb' 13 7) &&& enabled) ≠ 0 →
      classDisabled (raw.extractLsb' 13 7) psr = false) :
    classFields (cF5Fields raw) read psr enabled pr = architecturalClass raw fr psr pr := by
  rw [fclass_fields_matches]
  have reg : (f5Fields raw).extractLsb' 10 7 = raw.extractLsb' 13 7 := by
    unfold f5Fields
    bv_decide
  have mask : (f5Fields raw).extractLsb' 1 9 =
      raw.extractLsb' 20 7 ++ raw.extractLsb' 33 2 := by
    unfold f5Fields
    bv_decide
  have qp : (f5Fields raw).extractLsb' 29 6 = raw.extractLsb' 0 6 := by
    unfold f5Fields
    bv_decide
  have p1 : (f5Fields raw).extractLsb' 23 6 = raw.extractLsb' 6 6 := by
    unfold f5Fields
    bv_decide
  have p2 : (f5Fields raw).extractLsb' 17 6 = raw.extractLsb' 27 6 := by
    unfold f5Fields
    bv_decide
  have unc : (f5Fields raw).getLsbD 0 = raw.getLsbD 12 := by
    unfold f5Fields
    bv_decide
  unfold classFields architecturalClass
  dsimp only
  rw [reg, mask, qp, p1, p2, unc, fclass_qualified _ _ _ _ _ _ _ _ _ _ canonical truePred sound, view]

-- SDM Vol. 3 pp. 3:64–65, F5. Both membership spellings and compare
-- types share the encoding. Nonmembership exchanges the written destinations.
def Family : Prop :=
  (∀ unc : Bool, ∃ low high index, encoding low high index ∧
    (FullDecodeSpec.slotBits low high index).getLsbD 12 = unc) ∧
  (open IA64FpPublication in
    ∀ (s : IA64Slot.State) (o : IA64Alu.AluSlotOptions) (f : Cache)
      (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions)
      (site : Nat) (low high ip : Word) (index : BitVec 2),
      cBundlePublished s o f host abi exit site .FCLASS low high ip index =
        expectedBundlePublished s o f abi exit site .FCLASS low high ip index ∧
      (encoding low high index → (cBundlePublished s o f host abi exit site .FCLASS low high ip index).isSome = true)) ∧
  (∀ (low high : Word) (index : BitVec 2) (read : BitVec 7 → Source)
    (fr : BitVec 7 → Register) (psr : Word) (enabled : BitVec 32) (pr : Predicates),
    encoding low high index →
    let raw := FullDecodeSpec.slotBits low high index
    let reg := raw.extractLsb' 13 7
    canonicalSource (read reg) → sourceValue (read reg) = fr reg → pr 0 = true →
    ((cClassSet reg &&& enabled) ≠ 0 → classDisabled reg psr = false) →
    classFields (cF5Fields raw) read psr enabled pr = architecturalClass raw fr psr pr)

theorem family : Family := by
  refine ⟨?_, IA64FpPublication.publish_FCLASS, ?_⟩
  · intro unc
    refine ⟨if unc then 0x040000000000000c else 0x000000000000000c, 0x280000, 1, ?_⟩
    cases unc <;>
      unfold encoding FullDecodeSpec.aBundleEncoding FullDecodeSpec.formUnit
        FullDecodeSpec.aEncoding <;> decide
  · intro low high index read fr psr enabled pr _ raw reg
    exact fieldEffects raw read fr psr enabled pr

end IA64FpNativeClass
