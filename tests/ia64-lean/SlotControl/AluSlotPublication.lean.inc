/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open IA64GenericTail (Helper Operation Abi ExitOptions)
open IA64GenericBookkeeping (TcgValue moveIR orIR andIR xorIR)
open IA64Slot

inductive AluLabel where
  | predicate | sof | debug | iipa | suppression
  deriving DecidableEq

abbrev SlotBookkeeping := IA64GenericBookkeeping.GenericIR AluLabel

inductive PublishedAluOp where
  | value (op : IrValueInsn)
  | bookkeeping (op : SlotBookkeeping)
  deriving DecidableEq

structure TailBuilder where
  helper : Nat → Helper → List Operation
  leave : Nat → ExitOptions → List Operation

def sourceTail (host : IA64HelperEmitters.Host) (abi : Abi) : TailBuilder :=
  ⟨IA64GenericTail.cEmitHelper host abi, IA64GenericTail.cExit host abi⟩

def expectedTail (abi : Abi) : TailBuilder :=
  ⟨IA64GenericTail.emitHelper abi, IA64GenericTail.exit abi⟩

private theorem sourceTail_matches (host : IA64HelperEmitters.Host) (abi : Abi) :
    sourceTail host abi = expectedTail abi := by
  have helper := funext (fun site => funext (IA64GenericTail.helperPublication host abi site))
  have leave := funext (fun site => funext (IA64GenericTail.exitPublication host abi site))
  unfold sourceTail expectedTail
  rw [helper, leave]

private def callIR (t : TailBuilder) (site : Nat) (h : Helper) : List SlotBookkeeping :=
  (t.helper site h).map .generic

private def checkedAndIR (dst src : TcgValue AluLabel) (mask : Word) :
    Option (List SlotBookkeeping) :=
  if mask = 0 ∨ mask = -1 ∨ mask &&& (mask + 1) ≠ 0 then some (andIR dst src mask) else none

private def lowerEffect (t : TailBuilder) (site : Nat) : Effect → Option (List SlotBookkeeping)
  | .nop => some []
  | .write .psr (.band (.input .psr) (.literal mask)) => checkedAndIR .psr .psr mask
  | .write .psr (.bor (.input .psr) (.literal mask)) => some (orIR .psr .psr mask)
  | .write .psr (.bxor (.input .psr) (.literal mask)) =>
    if mask = -1 then none else some (xorIR .psr .psr mask)
  | .write .ip (.literal target) => some (moveIR .ip (.literal target))
  | .write .history (.literal origin) => some [.stI64 (.literal origin) .iipa]
  | .ifNonzero (.band (.input .psr) (.literal mask)) (.write .history (.literal origin)) => do
    let guard ← checkedAndIR (.guard .iipa) .psr mask
    return guard ++ [.brcondI64 false (.guard .iipa) 0 .iipa,
      .stI64 (.literal origin) .iipa, .setLabel .iipa]
  | .ifNonzero (.input .savedSuppression) .clearSuppression => some
    ([.ldI64 (.guard .suppression) .savedSuppression,
      .brcondI64 false (.guard .suppression) 0 .suppression] ++
    callIR t site .clearSuppression ++ [.setLabel .suppression])
  | .native payload => some (callIR t (site + 1)
    (.native payload.target.bundle payload.source.bundle (payload.packedSlots.setWidth 32)
      (payload.conditions.setWidth 32) payload.syndrome))
  | .sequence a b => do
    let first ← lowerEffect t site a
    let second ← lowerEffect t site b
    return first ++ second
  | _ => none

private def lowerControl (t : TailBuilder) (context : AluSlotOptions) (exit : ExitOptions)
    (site : Nat) : AluSlotOp → Option (List SlotBookkeeping)
  | .control op => lowerEffect t (site + 3) op
  | .debug (.maskPsr mask) => checkedAndIR (.guard .debug) .psr mask
  | .debug (.branchMasked .eq) => some [.brcondI64 false (.guard .debug) 0 .debug]
  | .debug (.branchMasked .ne) => some [.brcondI64 true (.guard .debug) 0 .debug]
  | .debug (.branchMasked _) => none
  | .debug (.instructionDebug ip ri) => some (callIR t site (.debug ip ri))
  | .debug .continuation => some [.setLabel .debug]
  | .frame .loadCfmSof => some [.ld8uCfmSofI32 (site + 1)]
  | .frame (.branchSof .gtu bound) => some [.brcondSofGtuI32 context.cachedSof (site + 1) bound .sof]
  | .frame (.branchSof .geu _) => none
  | .frame (.moveIp faultIp) => some (moveIR .ip (.literal faultIp))
  | .frame (.raiseException code ip raw slot) => some (callIR t (site + 2) (.raiseException code ip raw slot))
  | .frame .validLabel => some [.setLabel .sof]
  | .predicateBranch .eq qp => some [.brcondI64 false (.pr qp) 0 .predicate]
  | .predicateBranch .ne qp => some [.brcondI64 true (.pr qp) 0 .predicate]
  | .predicateBranch _ _ => none
  | .afterPredicate => some [.setLabel .predicate]
  | .saveSuppression mask => do
    let snapshot ← checkedAndIR (.suppression site) .psr mask
    return snapshot ++ [.stI64 (.suppression site) .savedSuppression]
  | .saveGroup start => some [.st8I32 (if start then 1 else 0) .groupStart]
  | .saveFaultSlot slot => some [.stI32 slot .faultSlot]
  | .lookupOrExit irq => some ((t.leave (site + 5) {exit with irqDeferred := irq}).map .generic)
  | .value _ => none

private def lowerSlotOp (t : TailBuilder) (context : AluSlotOptions) (exit : ExitOptions)
    (site : Nat) : AluSlotOp → Option (List PublishedAluOp)
  | .value op => some [.value op]
  | op => (lowerControl t context exit site op).map (List.map .bookkeeping)

def publishSlot (t : TailBuilder) (context : AluSlotOptions) (exit : ExitOptions)
    (site : Nat) : List AluSlotOp → Option (List PublishedAluOp)
  | [] => some []
  | op :: rest => do
    let emitted ← lowerSlotOp t context exit site op
    let next ← publishSlot t context exit site rest
    return emitted ++ next

private theorem publishes (t : TailBuilder) (ctx : AluSlotOptions) (exit : ExitOptions)
    (site : Nat) (steps : List AluSlotOp)
    (supported : ∀ op ∈ steps, (lowerSlotOp t ctx exit site op).isSome = true) :
    (publishSlot t ctx exit site steps).isSome = true := by
  induction steps with
  | nil => rfl
  | cons first remaining ih =>
    have head := supported first (List.mem_cons_self)
    have tail := ih (fun op member => supported op (List.mem_cons_of_mem _ member))
    cases h : lowerSlotOp t ctx exit site first <;>
      cases k : publishSlot t ctx exit site remaining <;> simp_all [publishSlot]

private theorem lowerRi (t : TailBuilder) (site : Nat) (known : Option Word) (next : Word) :
    (lowerEffect t site (riShape known next)).isSome = true := by
  cases known with
  | none => by_cases h : next = 0#64 <;> simp [riShape, h, lowerEffect, checkedAndIR]
  | some prior =>
    have proper : (prior ^^^ next) <<< 41#64 ≠ (-1 : Word) := by bv_decide
    by_cases h : next = prior
    · simp [riShape, h, lowerEffect]
    · have mask := show (prior ^^^ next) <<< (41 : Nat) ≠ 18446744073709551615#64 by
        simpa using proper
      simp [riShape, h, lowerEffect, mask]

private theorem lowerAdvance (t : TailBuilder) (site : Nat) (known : Option Word)
    (ip : Word) (slot : Slot) :
    (lowerEffect t site (advanceShape known ip slot)).isSome = true := by
  cases slot
  · exact lowerRi _ _ _ _
  · exact lowerRi _ _ _ _
  · have supported := lowerRi t site known (SDM.successor ip .third false).slot
    cases h : lowerEffect t site (riShape known (SDM.successor ip .third false).slot) <;>
      simp_all [advanceShape, lowerEffect]

private theorem lowerSuccess (t : TailBuilder) (site : Nat) (known : Option Bool)
    (record track : Bool) (ip : Word) :
    (lowerEffect t site (successShape known record track ip)).isSome = true := by
  cases record <;> cases track <;> cases known with
  | none => rfl
  | some cache => cases cache <;> rfl

private theorem lowerTrap (t : TailBuilder) (s : State) (o : AluSlotOptions)
    (site : Nat) (ip : Word) (slot : Slot) :
    (lowerEffect t site
      (trapShape s o.dynamicTrap o.singleStep o.virtual o.vaImplemented o.paImplemented ip slot)).isSome =
        true := by
  unfold trapShape
  split <;> split <;> rfl

private theorem valueSupported (t : TailBuilder) (ctx : AluSlotOptions) (exit : ExitOptions)
    (site : Nat) (values : List IrValueInsn) :
    ∀ op ∈ values.map AluSlotOp.value, (lowerSlotOp t ctx exit site op).isSome = true := by
  intro op member
  obtain ⟨value, _, rfl⟩ := List.mem_map.mp member
  rfl

private theorem frameSupported (t : TailBuilder) (ctx : AluSlotOptions) (exit : ExitOptions) (site : Nat)
    (dst : AluGR) (ip raw : Word) (index : BitVec 32) :
    ∀ op ∈ (frameOpsSpec dst ctx.facts.checkedSof ctx.cachedSof ip raw index).map AluSlotOp.frame,
      (lowerSlotOp t ctx exit site op).isSome = true := by
  intro op member
  unfold frameOpsSpec at member
  split at member
  · simp only [List.map_cons, List.map_nil, List.mem_cons, List.not_mem_nil, or_false] at member
    rcases member with rfl | rfl <;> rfl
  · split at member
    · simp at member
    · cases cached : ctx.cachedSof <;>
        simp only [cached, Bool.false_eq_true, if_false, if_true, List.nil_append, List.cons_append,
          List.map_cons, List.map_nil, List.mem_cons, List.not_mem_nil, or_false] at member
      · rcases member with rfl | rfl | rfl | rfl | rfl <;> rfl
      · rcases member with rfl | rfl | rfl | rfl <;> rfl

private theorem normalIssueSupported (t : TailBuilder) (o : AluSlotOptions)
    (exit : ExitOptions) (site : Nat) (d : IA64Tcg.Slot) (body : List IrValueInsn) :
    ∀ op ∈ normalIssueSpec o d body, (lowerSlotOp t o exit site op).isSome = true := by
  intro op member
  have bodyStep : ∀ op ∈ ((frameOpsSpec d.dst o.facts.checkedSof o.cachedSof
      d.ip d.raw (BitVec.ofNat 32 d.ri.val)).map AluSlotOp.frame) ++ body.map AluSlotOp.value,
      (lowerSlotOp t o exit site op).isSome = true := by
    intro op member
    rcases List.mem_append.mp member with frame | value
    · exact frameSupported t o exit site _ _ _ _ _ frame
    · exact valueSupported t o exit site body _ value
  cases h : o.facts.predicate with
  | none =>
    by_cases p0 : d.qp = 0
    · exact bodyStep op (by simpa only [normalIssueSpec, predicateGateSpec, p0, h, if_true] using member)
    · simp only [normalIssueSpec, predicateGateSpec, p0, h, if_false, List.singleton_append,
        List.mem_append, List.mem_cons, List.mem_singleton, List.not_mem_nil, or_false] at member
      rcases member with ((rfl | frame | value) | rfl)
      · rfl
      · exact bodyStep op (List.mem_append.mpr (Or.inl frame))
      · exact bodyStep op (List.mem_append.mpr (Or.inr value))
      · rfl
  | some truth =>
    cases truth
    · simp [normalIssueSpec, predicateGateSpec, h] at member
    · exact bodyStep op (by simpa only [normalIssueSpec, predicateGateSpec, h] using member)

private theorem issueSupported (t : TailBuilder) (o : AluSlotOptions)
    (exit : ExitOptions) (site : Nat) (d : IA64Tcg.Slot) (body : List IrValueInsn)
    (fast : Option (List IrValueInsn)) :
    ∀ op ∈ issueSpec o d body fast, (lowerSlotOp t o exit site op).isSome = true := by
  cases fast with
  | none => exact normalIssueSupported _ _ _ _ _ _
  | some instructions =>
    intro op member
    by_cases h : useFast d o
    · exact valueSupported _ _ _ _ _ _ (by simpa only [issueSpec, h, if_true] using member)
    · exact normalIssueSupported _ _ _ _ _ _ _ (by simpa only [issueSpec, h, if_false] using member)

private theorem debugSupported (t : TailBuilder) (o : AluSlotOptions)
    (exit : ExitOptions) (site : Nat) (ip : Word) (ri : BitVec 32) :
    ∀ op ∈ (debugOpsSpec o.dynamicDebug o.enabledDebug ip ri).map AluSlotOp.debug,
      (lowerSlotOp t o exit site op).isSome = true := by
  intro op member
  cases a : o.dynamicDebug <;> cases b : o.enabledDebug <;> simp [debugOpsSpec, a, b] at member
  · subst op
    rfl
  all_goals rcases member with rfl | rfl | rfl | rfl <;> rfl

private theorem slotSupported (t : TailBuilder) (s : State) (o : AluSlotOptions)
    (exit : ExitOptions) (site : Nat) (d : IA64Tcg.Slot) (body : List IrValueInsn)
    (fast : Option (List IrValueInsn)) :
    (publishSlot t o exit site (slotSpec s o d body fast)).isSome = true := by
  apply publishes
  intro op member
  simp only [slotSpec, List.mem_append, List.mem_singleton, List.mem_cons, List.not_mem_nil, or_false] at member
  rcases member with ((((rfl | debug) | snapshot) | issue) | (rfl | rfl | rfl)) | leave
  · simpa [lowerSlotOp, lowerControl] using
      lowerRi t (site + 3) o.knownRI (BitVec.ofNat 64 d.ri.val)
  · exact debugSupported t o exit site _ _ op debug
  · cases h : o.trackSuppression <;> simp [h] at snapshot
    subst op
    rfl
  · exact issueSupported t o exit site d body fast op issue
  · simpa [lowerSlotOp, lowerControl] using
      lowerSuccess t (site + 3) o.knownIC o.recordIIPA o.trackSuppression d.ip
  · simpa [lowerSlotOp, lowerControl] using
      lowerTrap t s o (site + 3) d.ip (IA64Add.realSlot d.ri)
  · simpa [lowerSlotOp, lowerControl] using
      lowerAdvance t (site + 3) (some (BitVec.ofNat 64 d.ri.val)) d.ip (IA64Add.realSlot d.ri)
  · cases h : o.trackSuppression <;> simp [h] at leave
    rcases leave with rfl | rfl | rfl <;> rfl

theorem publishedSlot_matches (s : State) (ctx : AluSlotOptions)
    (tag : Opcode) (low high ip : BitVec 64) (index : BitVec 2)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (encoding : FullDecodeSpec.aBundleEncoding
      FullDecodeImplementation.reservedUnit FullDecodeImplementation.mUnit
      FullDecodeImplementation.iUnit FullDecodeImplementation.bUnit FullDecodeImplementation.fUnit
      FullDecodeImplementation.lUnit FullDecodeImplementation.xUnit
      (format tag) low high index) :
    (cBundleSlotProgram s ctx tag low high ip index).bind (publishSlot (sourceTail host abi) ctx exit site) =
      publishSlot (expectedTail abi) ctx exit site
        (bundleSlotProgramSpec s ctx tag (sdmRecord tag (FullDecodeSpec.slotBits low high index) ip index)) := by
  rw [bundleSlotProgram_match _ _ _ _ _ _ _ encoding, sourceTail_matches]
  rfl

theorem publishedSlot_exists (s : State) (ctx : AluSlotOptions) (tag : Opcode)
    (d : IA64Tcg.Slot) (abi : Abi) (exit : ExitOptions) (site : Nat) :
    (publishSlot (expectedTail abi) ctx exit site (bundleSlotProgramSpec s ctx tag d)).isSome = true :=
  slotSupported _ _ _ _ _ _ _ _

open FullDecodeImplementation FullDecodeSpec in
theorem publishedOpcode (tag : Opcode) (s : State) (ctx : AluSlotOptions)
    (low high ip : BitVec 64) (index : BitVec 2)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat) :
    let actual :=
      (cBundleSlotProgram s ctx tag low high ip index).bind (publishSlot (sourceTail host abi) ctx exit site)
    let expected := publishSlot (expectedTail abi) ctx exit site
      (bundleSlotProgramSpec s ctx tag (sdmRecord tag (slotBits low high index) ip index))
    let assigned := aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format tag) low high index
    (assigned → actual = expected ∧ actual.isSome = true) ∧
      (¬ assigned → actual = none) := by
  dsimp only
  constructor
  · intro encoding
    have equality := publishedSlot_matches s ctx tag low high ip index host abi exit site encoding
    refine ⟨equality, ?_⟩
    rw [equality]
    exact publishedSlot_exists s ctx tag _ abi exit site
  · intro absent
    have noMatch : (decode tag low high ip index).getLsbD 394 = false := by
      cases h : (decode tag low high ip index).getLsbD 394
      · rfl
      · exact False.elim (absent ((decodeComplete tag low high ip index).2.mp h))
    simp only [cBundleSlotProgram, cBundleOrdinaryBody, cBundleIrValueOps, cBundleValueOps,
      noMatch, Bool.false_eq_true, if_false, Option.map_none]
    rfl

end IA64Alu
