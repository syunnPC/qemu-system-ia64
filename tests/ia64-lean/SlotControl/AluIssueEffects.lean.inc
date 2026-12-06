/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.I29Effects

open FullDecodeSpec ValueEffects
open IA64GenericTail (ExitOptions)

inductive Outcome where
  | normal (registers : Visible)
  | fault (state : Visible) (ip raw : Word) (slot : BitVec 32)

def executeChosen (v : Values) (path : Admission) (ops : List IrValueInsn) : Option Outcome :=
  match path with
  | .enter => (execute v ops).map (fun next => .normal (visible next))
  | .skip => some (.normal (visible v))
  | .illegal ip raw slot => some (.fault (visible v) ip raw slot)

def valuesOnly (steps : List PublishedAluOp) : List IrValueInsn :=
  steps.filterMap fun step => match step with | .value i => some i | _ => none

private theorem valuesAppend (a b : List PublishedAluOp) :
    valuesOnly (a ++ b) = valuesOnly a ++ valuesOnly b := by simp [valuesOnly]

private theorem publish_append_eq (t : TailBuilder) (o : AluSlotOptions) (x : ExitOptions)
    (site : Nat) (a b : List AluSlotOp) :
    publishSlot t o x site (a ++ b) = do
      let one ← publishSlot t o x site a
      let two ← publishSlot t o x site b
      return one ++ two := by
  induction a with
  | nil =>
    simp only [List.nil_append, publishSlot, Option.bind, List.nil_append]
    cases publishSlot t o x site b <;> rfl
  | cons insn rest ih =>
    simp only [List.cons_append, publishSlot, ih]
    cases lowerSlotOp t o x site insn <;> cases publishSlot t o x site rest <;>
      cases publishSlot t o x site b <;> simp [Option.bind, List.append_assoc]

private theorem frameValues (t : TailBuilder) (o : AluSlotOptions) (x : ExitOptions)
    (site : Nat) (ops : List FrameOp) (ir : List PublishedAluOp)
    (published : publishSlot t o x site (ops.map AluSlotOp.frame) = some ir) :
    valuesOnly ir = [] := by
  induction ops generalizing ir with
  | nil =>
    simp only [List.map_nil, publishSlot, Option.some.injEq] at published
    subst ir
    rfl
  | cons op rest ih =>
    cases before : lowerControl t o x site (.frame op)
    · simp [publishSlot, lowerSlotOp, before] at published
    · rename_i book
      cases post : publishSlot t o x site (rest.map AluSlotOp.frame)
      · simp [publishSlot, lowerSlotOp, before, post] at published
      · simp [publishSlot, lowerSlotOp, before, post, Option.bind] at published
        subst ir
        rw [valuesAppend, ih _ post]
        induction book <;> simp [valuesOnly, *]

private theorem bodyPublished (t : TailBuilder) (o : AluSlotOptions) (x : ExitOptions)
    (site : Nat) (ops : List IrValueInsn) :
    publishSlot t o x site (ops.map AluSlotOp.value) = some (ops.map PublishedAluOp.value) := by
  induction ops with
  | nil => rfl
  | cons op rest ih => simp [publishSlot, lowerSlotOp, ih, Option.bind]

private theorem bodyValues (ops : List IrValueInsn) : valuesOnly (ops.map PublishedAluOp.value) = ops := by
  induction ops with
  | nil => rfl
  | cons op rest ih =>
    change op :: valuesOnly (rest.map PublishedAluOp.value) = op :: rest
    rw [ih]

private theorem issuedValues (t : TailBuilder) (o : AluSlotOptions) (x : ExitOptions)
    (site : Nat) (d : IA64Tcg.Slot) (ops : List IrValueInsn) (pr : Bool)
    (facts : predicateSound d.qp o.facts.predicate pr)
    (take : pr = true) (ir : List PublishedAluOp)
    (published : publishSlot t o x site (normalIssueSpec o d ops) = some ir) :
    valuesOnly ir = ops := by
  have valueBody (code : List PublishedAluOp) (active :
      publishSlot t o x site ((frameOpsSpec d.dst o.facts.checkedSof o.cachedSof
        d.ip d.raw (BitVec.ofNat 32 d.ri.val)).map AluSlotOp.frame ++ ops.map AluSlotOp.value) =
        some code) : valuesOnly code = ops := by
    rw [publish_append_eq, bodyPublished] at active
    cases h : publishSlot t o x site ((frameOpsSpec d.dst o.facts.checkedSof o.cachedSof
        d.ip d.raw (BitVec.ofNat 32 d.ri.val)).map AluSlotOp.frame)
    · simp [h, Option.bind] at active
    · rename_i frame
      simp [h, Option.bind] at active
      subst code
      rw [valuesAppend, frameValues _ _ _ _ _ _ h, List.nil_append, bodyValues]
  have gate := predicateMatches d.qp o.facts.predicate pr facts
  cases h : predicateGateSpec d.qp o.facts.predicate
  · simp [h, taken, take] at gate
  · exact valueBody ir (by simpa only [normalIssueSpec, h] using published)
  · rename_i cond qp
    cases f : o.facts.predicate with
    | some k =>
      cases k <;> simp [f, predicateGateSpec] at h
    | none =>
      by_cases zero : d.qp = 0
      · simp [f, zero, predicateGateSpec] at h
      · simp [f, zero, predicateGateSpec] at h
        obtain ⟨rfl, rfl⟩ := h
        let packet := (frameOpsSpec d.dst o.facts.checkedSof o.cachedSof
          d.ip d.raw (BitVec.ofNat 32 d.ri.val)).map AluSlotOp.frame ++ ops.map AluSlotOp.value
        have shape : normalIssueSpec o d ops =
          [.predicateBranch .eq d.qp] ++ (packet ++ [.afterPredicate]) := by
          simp only [normalIssueSpec, predicateGateSpec, f, zero, if_false, packet, List.append_assoc]
        rw [shape, publish_append_eq, publish_append_eq] at published
        cases run : publishSlot t o x site packet
        · simp [run, publishSlot, lowerSlotOp, lowerControl, Option.bind] at published
        · rename_i inside
          have obs := valueBody inside run
          simp [run, publishSlot, lowerSlotOp, lowerControl, Option.bind, List.append_assoc] at published
          subst ir
          change valuesOnly (inside ++ [.bookkeeping (.setLabel .predicate)]) = ops
          rw [valuesAppend, obs]
          exact List.append_nil ops


def selectedIssue (d : IA64Tcg.Slot) (o : AluSlotOptions) (pr : Bool)
    (sof : BitVec 8) : Admission :=
  if taken pr (predicateGateSpec d.qp o.facts.predicate) then
    frameResult sof (frameOpsSpec d.dst o.facts.checkedSof o.cachedSof
      d.ip d.raw (BitVec.ofNat 32 d.ri.val))
  else .skip

def slotBefore (d : IA64Tcg.Slot) (o : AluSlotOptions) : List AluSlotOp :=
  [.control (riShape o.knownRI (BitVec.ofNat 64 d.ri.val))] ++
  (debugOpsSpec o.dynamicDebug o.enabledDebug d.ip (BitVec.ofNat 32 d.ri.val)).map .debug ++
  (if o.trackSuppression then [.saveSuppression ((1 <<< (37 : Nat)) |||
      (1 <<< (38 : Nat)) ||| (1 <<< (39 : Nat)) ||| (1 <<< (43 : Nat)) ||| (1 <<< (45 : Nat)))]
    else [])

def slotAfter (state : IA64Slot.State) (d : IA64Tcg.Slot) (o : AluSlotOptions) : List AluSlotOp :=
  let slot := IA64Add.realSlot d.ri
  let ri := BitVec.ofNat 64 d.ri.val
  let completion := IA64Slot.SDM.successor d.ip slot false
  [.control (successShape o.knownIC o.recordIIPA o.trackSuppression d.ip),
   .control (trapShape state o.dynamicTrap o.singleStep o.virtual o.vaImplemented o.paImplemented d.ip slot),
   .control (advanceShape (some ri) d.ip slot)] ++
  (if o.trackSuppression then
    [.saveGroup o.nextGroup, .saveFaultSlot (completion.slot.setWidth 32), .lookupOrExit o.irqDeferred]
   else [])

private theorem sharedSlot (state : IA64Slot.State) (d : IA64Tcg.Slot) (o : AluSlotOptions)
    (body : List IrValueInsn) :
    slotSpec state o d body none = slotBefore d o ++ normalIssueSpec o d body ++ slotAfter state d o := by
  simp only [slotSpec, slotBefore, slotAfter, issueSpec, List.append_assoc]

end IA64Alu.I29Effects
