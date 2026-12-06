/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open IA64Slot
open IA64GenericTail (ExitOptions)

private def featureFault (d : IA64Tcg.Slot) (code : BitVec 32) : List AluSlotOp :=
  [.frame (.moveIp d.ip), .frame (.raiseException code d.ip d.raw (BitVec.ofNat 32 d.ri.val))]

private def cFeaturePrelude (o : AluSlotOptions) (d : IA64Tcg.Slot) : List AluSlotOp :=
  [.control (emitRI o.knownRI (BitVec.ofNat 64 d.ri.val))] ++
  (cDebugOps o.dynamicDebug o.enabledDebug d.ip (BitVec.ofNat 32 d.ri.val)).map .debug ++
  (if o.trackSuppression then [.saveSuppression 0x28e000000000] else [])

private def featurePrelude (o : AluSlotOptions) (d : IA64Tcg.Slot) : List AluSlotOp :=
  [.control (riShape o.knownRI (BitVec.ofNat 64 d.ri.val))] ++
  (debugOpsSpec o.dynamicDebug o.enabledDebug d.ip (BitVec.ofNat 32 d.ri.val)).map .debug ++
  (if o.trackSuppression then [.saveSuppression ((1 <<< (37 : Nat)) |||
      (1 <<< (38 : Nat)) ||| (1 <<< (39 : Nat)) ||| (1 <<< (43 : Nat)) ||| (1 <<< (45 : Nat)))] else [])

private theorem featurePrelude_match (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    cFeaturePrelude o d = featurePrelude o d := by
  simp only [cFeaturePrelude, featurePrelude, riShape_matches, debugOps_match]
  rfl

private def cFeatureCompletion (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    List AluSlotOp :=
  let slot := IA64Add.realSlot d.ri
  [.control (emitSuccess o.knownIC o.recordIIPA o.trackSuppression d.ip),
   .control (emitNative s false o.dynamicTrap o.singleStep o.virtual o.vaImplemented o.paImplemented d.ip slot false),
   .control (emitAdvance (some (BitVec.ofNat 64 d.ri.val)) d.ip slot false)] ++
  (if o.trackSuppression then
    [.saveGroup o.nextGroup, .saveFaultSlot (cSuccessSlot slot), .lookupOrExit o.irqDeferred] else [])

private def featureCompletion (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    List AluSlotOp :=
  let slot := IA64Add.realSlot d.ri
  [.control (successShape o.knownIC o.recordIIPA o.trackSuppression d.ip),
   .control (trapShape s o.dynamicTrap o.singleStep o.virtual o.vaImplemented o.paImplemented d.ip slot),
   .control (advanceShape (some (BitVec.ofNat 64 d.ri.val)) d.ip slot)] ++
  (if o.trackSuppression then [.saveGroup o.nextGroup,
      .saveFaultSlot ((SDM.successor d.ip slot false).slot.setWidth 32), .lookupOrExit o.irqDeferred]
    else [])

private theorem featureCompletion_match (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    cFeatureCompletion s o d = featureCompletion s o d := by
  simp only [cFeatureCompletion, featureCompletion, successShape_matches, trapShape_matches,
    advanceShape_matches, successSlot_match d.ip]

private def cUnavailableFeature (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (code : BitVec 32) : List AluSlotOp :=
  let pre := cFeaturePrelude o d
  let issue := cPredicateGate d.qp o.facts.predicate
  let post := cFeatureCompletion s o d
  match issue with
  | .direct => pre ++ featureFault d code
  | .nullified => pre ++ post
  | .skipWhen cond qp =>
    pre ++ [.predicateBranch cond qp] ++ featureFault d code ++ [.afterPredicate] ++ post

private def unavailableFeatureSpec (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    List AluSlotOp :=
  let exception := featureFault d 2
  let post := featureCompletion s o d
  let afterPrelude := match predicateGateSpec d.qp o.facts.predicate with
  | .nullified => post
  | .direct => exception
  | .skipWhen cond qp => .predicateBranch cond qp :: (exception ++ [.afterPredicate] ++ post)
  featurePrelude o d ++ afterPrelude

private theorem unavailableFeature_matches (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    cUnavailableFeature s o d 2 = unavailableFeatureSpec s o d := by
  simp only [cUnavailableFeature, unavailableFeatureSpec, featurePrelude_match,
    featureCompletion_match, predicateGate_match]
  split <;> simp_all [List.append_assoc]

private theorem featurePrelude_supported (t : TailBuilder) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (exit : ExitOptions) (site : Nat) :
    (publishSlot t o exit site (featurePrelude o d)).isSome = true := by
  apply publishes
  intro step member
  simp only [featurePrelude, List.mem_append, List.mem_singleton] at member
  rcases member with (rfl | debug) | snapshot
  · simpa [lowerSlotOp, lowerControl] using lowerRi t (site + 3) o.knownRI (BitVec.ofNat 64 d.ri.val)
  · exact debugSupported t o exit site _ _ step debug
  · cases tracked : o.trackSuppression <;> simp [tracked] at snapshot
    subst step
    rfl

private theorem featureCompletion_supported (t : TailBuilder) (s : State)
    (o : AluSlotOptions) (d : IA64Tcg.Slot) (exit : ExitOptions) (site : Nat) :
    (publishSlot t o exit site (featureCompletion s o d)).isSome = true := by
  apply publishes
  intro step member
  simp only [featureCompletion, List.mem_append, List.mem_cons, List.not_mem_nil, or_false] at member
  rcases member with (rfl | rfl | rfl) | finish
  · simpa [lowerSlotOp, lowerControl] using
      lowerSuccess t (site + 3) o.knownIC o.recordIIPA o.trackSuppression d.ip
  · simpa [lowerSlotOp, lowerControl] using lowerTrap t s o (site + 3) d.ip (IA64Add.realSlot d.ri)
  · simpa [lowerSlotOp, lowerControl] using
      lowerAdvance t (site + 3) (some (BitVec.ofNat 64 d.ri.val)) d.ip (IA64Add.realSlot d.ri)
  · cases tracked : o.trackSuppression <;> simp [tracked] at finish
    rcases finish with rfl | rfl | rfl <;> rfl

private theorem publish_append (t : TailBuilder) (o : AluSlotOptions)
    (exit : ExitOptions) (site : Nat) (first rest : List AluSlotOp)
    (head : (publishSlot t o exit site first).isSome = true)
    (tail : (publishSlot t o exit site rest).isSome = true) :
    (publishSlot t o exit site (first ++ rest)).isSome = true := by
  induction first with
  | nil => exact tail
  | cons op remaining ih =>
    cases step : lowerSlotOp t o exit site op <;>
      cases old : publishSlot t o exit site remaining <;> simp_all [publishSlot, List.cons_append]
    cases next : publishSlot t o exit site (remaining ++ rest) <;> simp_all

private theorem unavailableFeature_supported (t : TailBuilder) (s : State)
    (o : AluSlotOptions) (d : IA64Tcg.Slot) (exit : ExitOptions) (site : Nat) :
    (publishSlot t o exit site (unavailableFeatureSpec s o d)).isSome = true := by
  unfold unavailableFeatureSpec
  apply publish_append _ _ _ _ _ _ (featurePrelude_supported t o d exit site)
  have fault : (publishSlot t o exit site (featureFault d 2)).isSome = true := rfl
  have normal := featureCompletion_supported t s o d exit site
  cases fact : o.facts.predicate with
  | none =>
    by_cases p0 : d.qp = 0
    · simpa only [predicateGateSpec, fact, p0, if_true] using fault
    · simp only [predicateGateSpec, fact, p0, if_false]
      change (publishSlot t o exit site
        ([.predicateBranch .eq d.qp] ++ (featureFault d 2 ++ [.afterPredicate] ++ featureCompletion s o d))).isSome =
        true
      apply publish_append _ _ _ _ _ _ (by rfl)
      apply publish_append
      · exact publish_append _ _ _ _ _ _ fault (by rfl)
      · exact normal
  | some value =>
    cases value
    · simpa only [predicateGateSpec, fact] using normal
    · simpa only [predicateGateSpec, fact] using fault

end IA64Alu
