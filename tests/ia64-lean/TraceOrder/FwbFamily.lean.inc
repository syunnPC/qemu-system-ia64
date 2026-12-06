/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace IA64FwbFamily
set_option maxRecDepth 16384
set_option maxHeartbeats 2000000

open FullDecodeSpec FullDecodeImplementation

def Publication : Prop :=
∀ {α : Type} (low high ip : FullDecodeSpec.Word) (index : BitVec 2)
    (s : IA64Add.Joined α) (context : IA64Add.Context) (cachedRI : Option (BitVec 8))
    (knownZero knownOne : FullDecodeSpec.Word) (host : IA64FenceEmission.Host) (abi : IA64FenceEmission.Abi) (site : Nat)
    (tb : IA64FenceEmission.TbContext) (pcNext : FullDecodeSpec.Word),
    (IA64SystemM24.legal IA64SystemM24.Form.fwb low high index) →
    let raw := FullDecodeSpec.slotBits low high index
    let reference := IA64FenceEmission.referenceDecoded raw ip index
    let qp := raw.extractLsb' 0 6
    let c := {context with knownRI := cachedRI.map (fun v : BitVec 8 => v.zeroExtend 64)}
    let template := FullDecodeSpec.templateBits low
    let srcC := {c with stopAfter := FullDecodeImplementation.cStop template index}
    let refC := {c with stopAfter := IA64Add.templateAddStop template index}
    IA64FenceEmission.PredicateSound knownZero knownOne qp (IA64FenceEmission.runtimePredicate s) →
    IA64Add.EntryFacts s reference refC →
    let w := IA64SystemM24.wire IA64SystemM24.Form.fwb low high ip index
    let src := IA64FenceEmission.projectedSlot w
    let sqp := w.extractLsb' 218 6
    let actual := IA64FenceEmission.sourceSlotPublication host abi site s.control ⟨src.ip, (IA64Add.realSlot src.ri).number⟩
      (IA64Add.realSlot src.ri) srcC (IA64SystemM24.cEmptyBody sqp (IA64FenceEmission.cachedPredicate knownZero knownOne sqp)) tb.options
    let expected := IA64FenceEmission.referenceSlotPublication abi site s.control reference.ip (IA64Add.realSlot reference.ri) refC
      (IA64SystemM24.emptyBody qp (IA64FenceEmission.cachedPredicate knownZero knownOne qp)) tb.options
    w.getLsbD 394 = true ∧
    IA64FenceEmission.Stream.sourceSlot actual src.ip (IA64Add.realSlot src.ri) srcC
      (IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb) pcNext =
    IA64FenceEmission.Stream.referenceStream expected reference.ip (IA64Add.realSlot reference.ri) refC
      (IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb) pcNext ∧
    IA64Add.emittedSlot s src (IA64SystemM24.outcome s sqp) srcC =
      IA64Add.referenceSlot s reference (IA64SystemM24.outcome s qp) refC

-- SDM Vol. 3 p. 3:141 permits the hint to leave all pending writes alone.
-- Its instruction-specific stream may contain only qualifier control.
def hintOnly : IA64FenceEmission.Op → Bool
  | .brcondEqI64 _ _ | .setLabel => true
  | _ => false

theorem noForcedFlush (qp : BitVec 6) (known : Option Bool) :
    (IA64SystemM24.cEmptyBody qp known).all hintOnly = true := by
  rw [IA64SystemM24.emptyBody_matches]
  cases known with
  | none =>
      change (if qp = 0#6 then [] else [_, _]).all hintOnly = true
      split <;> rfl
  | some _ => rfl

def Family : Prop :=
  IA64SystemM24.legal .fwb 0x2000000000#64 0#64 0#2 ∧
  Publication ∧
  (∀ qp known, (IA64SystemM24.cEmptyBody qp known).all hintOnly = true)

theorem family : Family := by
  refine ⟨?_, IA64SystemM24.fwbStream, noForcedFlush⟩
  unfold IA64SystemM24.legal IA64SystemM24.encodingForm aBundleEncoding formUnit aEncoding
  decide

end IA64FwbFamily
