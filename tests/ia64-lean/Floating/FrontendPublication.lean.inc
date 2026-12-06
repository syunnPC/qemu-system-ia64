/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpPublication

open IA64Alu FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Operation Abi ExitOptions)

structure Tail where
  shared : TailBuilder
  sync : Nat → List Operation

private def cSync (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) : List Operation :=
  let wrapper := IA64HelperEmitters.compiled_sync_rotating_fr host
  let resolve := fun p : IA64HelperEmitters.Operand =>
    IA64GenericTail.Operand.mk p.conversion .env
  IA64GenericTail.cAppendCall abi site (wrapper.result.map resolve).toList
    (wrapper.inputs.map resolve) wrapper.metadata

private def expectedSync (abi : Abi) (site : Nat) : List Operation :=
  let declaration : IA64HelperEmitters.Declaration := ⟨"sync_rotating_fr", .noResult, [.env], 0⟩
  IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩]
    (IA64HelperEmitters.expectedMetadata declaration)

def cTail (host : IA64HelperEmitters.Host) (abi : Abi) : Tail :=
  ⟨sourceTail host abi, cSync host abi⟩

def expectedTailBuilder (abi : Abi) : Tail :=
  ⟨expectedTail abi, expectedSync abi⟩

private theorem tail_matches (host : IA64HelperEmitters.Host) (abi : Abi) :
    cTail host abi = expectedTailBuilder abi := by
  have sync : cSync host abi = expectedSync abi := by
    funext site
    cases host <;> simp only [cSync, expectedSync, IA64GenericTail.callPublication] <;> rfl
  simp only [cTail, expectedTailBuilder, sourceTail_matches, sync]

/-- Generic operations before optimization. The two local branch labels
are scoped to the selected FP slot and have distinct temporary operands. -/
inductive FpOp where
  | moveQualifier (value : PredicateValue)
  | movePredicateZero (target : Fin 64)
  | movePredicateIfFalse (target : Fin 64) (qualifier : PredicateValue)
  | brcondQualifierEqZero (qualifier : PredicateValue)
  | predicateLabel
  | andPsrToDisabled (mask : Word)
  | branchIfEnabled
  | shiftDisabledToIsr (bits : Nat)
  | stI64 (offset : IA64FpMemory.Offset)
  | enabled
  | ld8uI32 (current : Bool) (offset : IA64FpMemory.Offset)
  | branchIfRotationMatches
  | rotationMatches

inductive Published where
  | common (op : PublishedAluOp)
  | fp (op : FpOp)
  | helper (op : Operation)

private def lowerLocal (t : Tail) (i : IA64Tcg.Slot) (site : Nat) :
    LocalOp → List Published
  | .saveQualifier value => [.fp (.moveQualifier value)]
  | .clearPredicate target => [.fp (.movePredicateZero target)]
  | .clearPredicateIfFalse target qualifier => [.fp (.movePredicateIfFalse target qualifier)]
  | .branchIfFalse qualifier => [.fp (.brcondQualifierEqZero qualifier)]
  | .afterPredicate => [.fp .predicateLabel]
  | .maskDisabled mask => [.fp (.andPsrToDisabled mask)]
  | .branchEnabled => [.fp .branchIfEnabled]
  | .disabledIsrShift shift => [.fp (.shiftDisabledToIsr shift)]
  | .storeIsr => [.fp (.stI64 IA64FpMemory.isr)]
  | .disabledException code =>
    [Published.common (.bookkeeping (.movI64 .ip (.literal i.ip)))] ++
      (t.shared.helper (site + 6) (.raiseException code i.ip 0 (BitVec.ofNat 32 i.ri.val))).map .helper
  | .enabled => [.fp .enabled]
  | .loadRotation => [.fp (.ld8uI32 true IA64FpMemory.currentRotation)]
  | .loadMaterializedRotation => [.fp (.ld8uI32 false IA64FpMemory.materializedRotation)]
  | .branchRotationMatches => [.fp .branchIfRotationMatches]
  | .syncRotation => (t.sync (site + 7)).map .helper
  | .rotationMatches => [.fp .rotationMatches]

private def lowerStep (t : Tail) (o : AluSlotOptions) (i : IA64Tcg.Slot) (exit : ExitOptions)
    (site : Nat) : Step → Option (List Published)
  | .common step => (lowerSlotOp t.shared o exit site step).map (List.map .common)
  | .fp op => some (lowerLocal t i site op)
  | .helper ops => some (ops.map .helper)

def publish (t : Tail) (o : AluSlotOptions) (i : IA64Tcg.Slot) (exit : ExitOptions)
    (site : Nat) : List Step → Option (List Published)
  | [] => some []
  | step :: rest => do
    let head ← lowerStep t o i exit site step
    let tail ← publish t o i exit site rest
    return head ++ tail

private theorem published_append (t : Tail) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (exit : ExitOptions) (site : Nat) (head tail : List Step)
    (headPresent : (publish t o i exit site head).isSome = true)
    (tailPresent : (publish t o i exit site tail).isSome = true) :
    (publish t o i exit site (head ++ tail)).isSome = true := by
  induction head with
  | nil => exact tailPresent
  | cons step rest ih =>
    cases first : lowerStep t o i exit site step <;>
      cases prior : publish t o i exit site rest <;>
      simp_all [publish, List.cons_append]
    cases full : publish t o i exit site (rest ++ tail) <;> simp_all

private theorem publish_common (t : Tail) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (exit : ExitOptions) (site : Nat) (steps : List AluSlotOp) :
    publish t o i exit site (steps.map Step.common) =
      (publishSlot t.shared o exit site steps).map (List.map Published.common) := by
  induction steps with
  | nil => rfl
  | cons step rest ih =>
    simp only [List.map_cons, publish, lowerStep, ih]
    cases first : lowerSlotOp t.shared o exit site step <;>
      cases tail : publishSlot t.shared o exit site rest <;>
      simp [publishSlot, first, tail]

private theorem publish_fp (t : Tail) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (exit : ExitOptions) (site : Nat) (steps : List LocalOp) :
    (publish t o i exit site (steps.map Step.fp)).isSome = true := by
  induction steps with
  | nil => rfl
  | cons step rest ih =>
    cases tail : publish t o i exit site (rest.map Step.fp) <;> simp_all [publish, lowerStep]

private theorem supported (t : Tail) (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (abi : Abi) (i : IA64Tcg.Slot) (operands : Operands) (ctl : PredicateControl)
    (op : Opcode) (exit : ExitOptions) (site : Nat) :
    (publish t o i exit site (expectedSelected s o f abi site op i operands ctl)).isSome = true := by
  have pre : (publish t o i exit site ((featurePrelude o i).map Step.common)).isSome = true := by
    simpa [publish_common] using featurePrelude_supported t.shared o i exit site
  have post : (publish t o i exit site ((featureCompletion s o i).map Step.common)).isSome = true := by
    simpa [publish_common] using featureCompletion_supported t.shared s o i exit site
  have fail : (publish t o i exit site ((featureFault i 2).map Step.common)).isSome = true := by
    rw [publish_common]
    rfl
  have payload : (publish t o i exit site
      ((expectedAdmission f op operands).map Step.fp ++ [.helper (expectedCall abi site operands op)])).isSome =
      true := published_append _ _ _ _ _ _ _ (publish_fp _ _ _ _ _ _) rfl
  unfold expectedSelected
  simp only [List.append_assoc]
  split
  · apply published_append _ _ _ _ _ _ _ pre
    exact published_append _ _ _ _ _ _ _ (publish_fp _ _ _ _ _ _) fail
  · apply published_append _ _ _ _ _ _ _ pre
    apply published_append _ _ _ _ _ _ _ (publish_fp _ _ _ _ _ _)
    apply published_append _ _ _ _ _ _ _ (publish_fp _ _ _ _ _ _)
    split
    · exact post
    · apply published_append
      · split
        · exact fail
        · simpa only [List.append_assoc] using payload
      · split
        · rfl
        · exact post
    · change (publish t o i exit site ([_] ++ _)).isSome = true
      apply published_append _ _ _ _ _ _ _ rfl
      apply published_append
      · split
        · exact fail
        · simpa only [List.append_assoc] using payload
      · exact published_append _ _ _ _ _ _ _ rfl post

def cBundlePublished (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2) : Option (List Published) :=
  (cBundleSteps s o f host abi site op low high ip index).bind
    (publish (cTail host abi) o (emittedRecord (decoder op low high ip index)) exit site)

def expectedBundlePublished (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (abi : Abi) (exit : ExitOptions) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2) : Option (List Published) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm op) low high ip index
  (expectedBundleSteps s o f abi site op low high ip index).bind
    (publish (expectedTailBuilder abi) o (emittedRecord wire) exit site)

theorem publication (s : IA64Slot.State) (o : AluSlotOptions) (f : Cache)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2) :
    cBundlePublished s o f host abi exit site op low high ip index =
      expectedBundlePublished s o f abi exit site op low high ip index ∧
    (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm op) low high index →
      (cBundlePublished s o f host abi exit site op low high ip index).isSome = true) := by
  have same : cBundlePublished s o f host abi exit site op low high ip index =
      expectedBundlePublished s o f abi exit site op low high ip index := by
    simp only [cBundlePublished, expectedBundlePublished,
      (bundleSteps_match s o f host abi site op low high ip index).1, tail_matches,
      (decoder_matches op low high ip index).1]
  refine ⟨same, ?_⟩
  intro encoded
  have selected := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (encodingForm op) low high ip index).mpr encoded
  simp only [same, expectedBundlePublished, expectedBundleSteps, selected, if_true, Option.bind_some]
  exact supported _ _ _ _ _ _ _ _ _ _ _

end IA64FpPublication
