/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Movl

open IA64Alu FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open IA64Slot (Effect emitSuccess emitNative emitAdvance)

private def cMoveBody (o : AluSlotOptions) (d : IA64Tcg.Slot) : List IrValueInsn :=
  (if d.dst = 0 then [] else cIrValue o.valueCaps (.movi, [.gr d.dst, .immediate d.imm])) ++
    (cPackedConstant false (cPackedNaTFact o.masksClear o.masksSet d.dst) d.dst o.masksDirty).flatMap
      (cIrValue o.valueCaps ∘ bindNaTOp)

private def moveSpec (o : AluSlotOptions) (d : IA64Tcg.Slot) : List IrValueInsn :=
  (if d.dst = 0 then [] else [⟨.mov, [.gr d.dst, .constant d.imm]⟩]) ++
    (packedClearSetSpec false (packedNaTFactSpec o.masksClear o.masksSet d.dst) d.dst o.masksDirty).flatMap
      (irValueSpec o.valueCaps ∘ bindNaTOp)

private theorem moveMatches (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    cMoveBody o d = moveSpec o d := by
  have wrappers : cIrValue o.valueCaps = irValueSpec o.valueCaps := funext (irValue_match o.valueCaps)
  simp only [cMoveBody, moveSpec, wrappers, packedNaTFact_match, packedConstant]
  rfl

private def cLongTail (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (stop : Bool) : List AluSlotOp :=
  [.control (emitSuccess o.knownIC o.recordIIPA o.trackSuppression d.ip),
   .control (emitNative s false o.dynamicTrap o.singleStep o.virtual o.vaImplemented
     o.paImplemented d.ip (IA64Add.realSlot d.ri) true),
   .control (emitAdvance (some (BitVec.ofNat 64 d.ri.val)) d.ip (IA64Add.realSlot d.ri) true)] ++
  (if o.trackSuppression then [.saveGroup stop, .saveFaultSlot 0, .lookupOrExit o.irqDeferred] else [])

private def mlxTrap (s : IA64Slot.State) (o : AluSlotOptions) (ip : Word) : Effect :=
  if o.dynamicTrap || o.singleStep || !(if o.virtual then o.vaImplemented else o.paImplemented) then
    .native (IA64Slot.SDM.trapPayload s ip .second true)
  else .nop

private def mlxAdvance (ip : Word) : Effect :=
  .sequence (riShape (some 1) 0) (.write .ip (.literal (ip + 16)))

private def mlxTail (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (stop : Bool) : List AluSlotOp :=
  [.control (successShape o.knownIC o.recordIIPA o.trackSuppression d.ip),
   .control (mlxTrap s o d.ip), .control (mlxAdvance d.ip)] ++
  (if o.trackSuppression then [.saveGroup stop, .saveFaultSlot 0, .lookupOrExit o.irqDeferred] else [])

private theorem mlxTail_matches (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (slot : d.ri = 1) (stop : Bool) : cLongTail s o d stop = mlxTail s o d stop := by
  have tr :
      emitNative s false o.dynamicTrap o.singleStep o.virtual o.vaImplemented o.paImplemented
        d.ip .second true = mlxTrap s o d.ip := by
    simp [emitNative, mlxTrap, IA64Slot.SDM.trapPayload, IA64Slot.SDM.successor,
      IA64Slot.SDM.completionSlot, IA64Slot.Slot.number]
  have next : emitAdvance (some 1) d.ip .second true = mlxAdvance d.ip := by
    simp [emitAdvance, mlxAdvance, IA64Slot.Slot.number, riShape_matches]
  simp only [cLongTail, mlxTail, successShape_matches, slot,
    show IA64Add.realSlot (1 : Fin 3) = .second by rfl, tr, next]
  rfl

private theorem mlxTail_supported (t : TailBuilder) (s : IA64Slot.State) (o : AluSlotOptions)
    (d : IA64Tcg.Slot) (exit : ExitOptions) (site : Nat) (stop : Bool) :
    (publishSlot t o exit site (mlxTail s o d stop)).isSome = true := by
  apply publishes
  intro op member
  simp only [mlxTail, List.mem_append, List.mem_cons, List.not_mem_nil, or_false] at member
  rcases member with (rfl | rfl | rfl) | finish
  · simpa [lowerSlotOp, lowerControl] using
      lowerSuccess t (site + 3) o.knownIC o.recordIIPA o.trackSuppression d.ip
  · unfold mlxTrap
    split <;> split <;> rfl
  · rfl
  · cases tracked : o.trackSuppression <;> simp [tracked] at finish
    rcases finish with rfl | rfl | rfl <;> rfl

def cPublished (s : IA64Slot.State) (o : AluSlotOptions) (host : IA64HelperEmitters.Host)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (low high ip : Word) (index : BitVec 2) :
    Option (List PublishedAluOp) :=
  let d := projected (bundleMOVL low high ip index)
  publishSlot (sourceTail host abi) o exit site
    (cFeaturePrelude o d ++ cNormalIssue o d (cMoveBody o d) ++
      cLongTail s o d (cLongStop low high ip index))

def architecturalPublished (s : IA64Slot.State) (o : AluSlotOptions) (abi : Abi)
    (exit : ExitOptions) (site : Nat) (low high ip : Word) : Option (List PublishedAluOp) :=
  let d := architectural low high ip
  publishSlot (expectedTail abi) o exit site
    (featurePrelude o d ++ normalIssueSpec o d (moveSpec o d) ++
      mlxTail s o d (decide (templateBits low = 5)))

theorem publication (s : IA64Slot.State) (o : AluSlotOptions) (host : IA64HelperEmitters.Host)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (low high ip : Word) (index : BitVec 2)
    (legal : longBundleEncoding .movl low high index) :
    cPublished s o host abi exit site low high ip index =
      architecturalPublished s o abi exit site low high ip ∧
      (cPublished s o host abi exit site low high ip index).isSome = true := by
  have stop := (MOVL_legal low high ip index legal).2.2.2
  have ordinary (d : IA64Tcg.Slot) : cNormalIssue o d (moveSpec o d) = normalIssueSpec o d (moveSpec o d) := by
    simp only [cNormalIssue, normalIssueSpec, frameOps_match, predicateGate_match]
    split <;> rfl
  refine ⟨?_, ?_⟩
  · simp only [cPublished, architecturalPublished, wireMatches _ _ _ _ legal, stop,
      sourceTail_matches, featurePrelude_match, moveMatches, ordinary,
      mlxTail_matches s o (architectural low high ip) rfl]
  · simp only [cPublished, wireMatches _ _ _ _ legal, stop, sourceTail_matches, featurePrelude_match,
      moveMatches, ordinary, mlxTail_matches s o (architectural low high ip) rfl]
    apply publish_append
    · apply publish_append
      · exact featurePrelude_supported _ _ _ _ _
      · exact publishes _ _ _ _ _ (normalIssueSupported _ _ _ _ _ _)
    · exact mlxTail_supported _ _ _ _ _ _ _

theorem verifiedWithPublication :
    (∀ {α : Type} (low high ip : BitVec 64) (index : BitVec 2)
        (s : IA64Add.Joined α) (facts : IA64Tcg.Facts) (c : IA64Add.Context),
      let decoded := IA64Movl.projected (FullDecodeImplementation.bundleMOVL low high ip index)
      FullDecodeSpec.longBundleEncoding .movl low high index →
      IA64Tcg.Sound s.data decoded facts →
      IA64Add.EntryFacts s decoded
        {c with stopAfter := FullDecodeImplementation.cLongStop low high ip index} →
      FullDecodeImplementation.bundleMOVL low high ip 2 = 0 ∧
        IA64Movl.sourceBundleStep low high ip index s facts c =
          IA64Movl.architecturalBundleStep low high ip s c) ∧
    (∀ {α : Type} (low high ip : BitVec 64) (index : BitVec 2)
        (s : IA64Tcg.State α) (facts : IA64Tcg.Facts),
      let decoded := IA64Movl.projected (FullDecodeImplementation.bundleMOVL low high ip index)
      let spec := IA64Movl.architectural low high ip
      FullDecodeSpec.longBundleEncoding .movl low high index →
      IA64Tcg.Sound s decoded facts →
      IA64Tcg.SDM.qualified s spec.qp = true →
      IA64Tcg.SDM.legalTarget s spec.dst = true →
      ∃ result, IA64Movl.emittedData s decoded facts = .committed result ∧
        result.gr spec.dst = FullDecodeSpec.longImm .movl
          (FullDecodeSpec.slotBits low high 1) (FullDecodeSpec.slotBits low high 2) ∧
        IA64Tcg.SDM.nat result spec.dst = false) ∧
    (∀ (s : IA64Slot.State) (o : IA64Alu.AluSlotOptions) (host : IA64HelperEmitters.Host)
      (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat)
      (low high ip : BitVec 64) (index : BitVec 2),
      FullDecodeSpec.longBundleEncoding .movl low high index →
        IA64Movl.cPublished s o host abi exit site low high ip index =
          IA64Movl.architecturalPublished s o abi exit site low high ip ∧
        (IA64Movl.cPublished s o host abi exit site low high ip index).isSome = true)
  := ⟨verified.1, verified.2, publication⟩

end IA64Movl
