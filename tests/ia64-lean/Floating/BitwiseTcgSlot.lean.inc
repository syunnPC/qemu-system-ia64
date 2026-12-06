/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpBitwise

open IA64Alu FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

structure Context where
  bank : IA64FpPublication.Cache
  registers : Cache
  caps : Capabilities
  reverseOperandRead : Bool

private def regs (wire : Observation) : Sources :=
  ⟨wire.extractLsb' 210 7, wire.extractLsb' 202 7, wire.extractLsb' 194 7⟩

private def cBanks (f : IA64FpPublication.Cache) (opcode : Opcode) (i : Sources) : List IA64FpPublication.LocalOp :=
  let bank := IA64FpPublication.cBank
  let second := if (sourceDispatch opcode).1 = .packedCopy then 0 else bank i.second
  let access := (bank i.first ||| second) ||| bank i.destination
  IA64FpPublication.cDisabledOps access f.enabled ++
    IA64FpPublication.cRotationOps access f.rotatingSynced

private def expectedBanks (f : IA64FpPublication.Cache) (opcode : Opcode) (i : Sources) : List IA64FpPublication.LocalOp :=
  let bank := IA64FpPublication.referenceBank
  let second := if (encodingDispatch opcode).1 = .packedCopy then 0 else bank i.second
  let sets := bank i.first ||| second ||| bank i.destination
  IA64FpPublication.referenceDisabledOps sets f.enabled ++
    IA64FpPublication.referenceRotationOps sets f.rotatingSynced

private theorem banks_match (f : IA64FpPublication.Cache) (opcode : Opcode) (i : Sources) :
    cBanks f opcode i = expectedBanks f opcode i := by
  simp only [cBanks, expectedBanks, dispatch_matches, IA64FpPublication.bank_matches,
    IA64FpPublication.disabled_match, IA64FpPublication.rotation_match]

inductive Segment (Result : Type) where
  | common (ops : List AluSlotOp)
  | fp (ops : List IA64FpPublication.LocalOp)
  | body (ops : List Result)

private def cProgram (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (invalid : Prop) [Decidable invalid] (banks : List IA64FpPublication.LocalOp)
    (payload : List Result) : List (Segment Result) :=
  let pre := Segment.common (cFeaturePrelude o i)
  let tail := Segment.common (cFeatureCompletion s o i)
  let fault := Segment.common (featureFault i 2)
  let body := if invalid then [fault] else [.fp banks, .body payload]
  pre ::
    match cPredicateGate i.qp o.facts.predicate with
    | .nullified => [tail]
    | .direct => if invalid then [fault] else body ++ [tail]
    | .skipWhen cond qp => Segment.common [.predicateBranch cond qp] :: body ++ [.common [.afterPredicate], tail]

private def expectedProgram (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (faulting : Prop) [Decidable faulting] (banks : List IA64FpPublication.LocalOp)
    (payload : List Result) : List (Segment Result) :=
  let first := Segment.common (featurePrelude o i)
  let finish := Segment.common (featureCompletion s o i)
  let execute := if faulting then [.common (featureFault i 2)] else [.fp banks, .body payload]
  first ::
    match predicateGateSpec i.qp o.facts.predicate with
    | .nullified => [finish]
    | .direct => execute ++ if faulting then [] else [finish]
    | .skipWhen cond qp => .common [.predicateBranch cond qp] :: (execute ++ [.common [.afterPredicate], finish])

private theorem programs_match (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (invalid faulting : Prop) [Decidable invalid] [Decidable faulting]
    (tests : invalid ↔ faulting)
    (banks : List IA64FpPublication.LocalOp) (payload : List Result) :
    cProgram s o i invalid banks payload = expectedProgram s o i faulting banks payload := by
  simp only [cProgram, expectedProgram, tests, featurePrelude_match, featureCompletion_match,
    predicateGate_match, List.cons_append, List.nil_append]
  cases issuance : predicateGateSpec i.qp o.facts.predicate <;>
    by_cases bad : faulting <;> simp only [bad, if_true, if_false, List.append_nil]

private def cSlot (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (op : Opcode) (input : IA64Tcg.Slot) (i : Sources) : List (Segment Published) :=
  cProgram s o input (i.destination ≤ 1) (cBanks f.bank op i)
    (cPublishedBody host abi (site + 8) f.caps f.registers op i f.reverseOperandRead)

private def expectedSlot (s : IA64Slot.State) (o : AluSlotOptions) (f : Context) (abi : Abi)
    (site : Nat) (op : Opcode) (input : IA64Tcg.Slot) (i : Sources) : List (Segment Published) :=
  expectedProgram s o input (i.destination = 0 ∨ i.destination = 1) (expectedBanks f.bank op i)
    (expectedPublishedBody abi (site + 8) f.caps f.registers op i f.reverseOperandRead)

private theorem slot_match (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (op : Opcode) (input : IA64Tcg.Slot) (i : Sources) :
    cSlot s o f host abi site op input i = expectedSlot s o f abi site op input i := by
  unfold cSlot expectedSlot
  rw [banks_match, bodyPublication]
  exact programs_match _ _ _ _ _ (fixedRegister i.destination) _ _

abbrev SlotPublished (Result : Type) := Sum IA64FpPublication.Published Result

private def lowerSegment (t : IA64FpPublication.Tail) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (exit : ExitOptions) (site : Nat) : Segment Result → Option (List (SlotPublished Result))
  | .common ops => (IA64FpPublication.publish t o i exit site (ops.map .common)).map (List.map .inl)
  | .fp ops => (IA64FpPublication.publish t o i exit site (ops.map .fp)).map (List.map .inl)
  | .body ops => some (ops.map .inr)

def publishSlotProgram (t : IA64FpPublication.Tail) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (exit : ExitOptions) (site : Nat) : List (Segment Result) → Option (List (SlotPublished Result))
  | [] => some []
  | segment :: rest => do
    let first ← lowerSegment t o i exit site segment
    let more ← publishSlotProgram t o i exit site rest
    return first ++ more

private theorem available (t : IA64FpPublication.Tail) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (exit : ExitOptions) (site : Nat) (xs : List (Segment Result))
    (ops : ∀ entry ∈ xs, (lowerSegment t o i exit site entry).isSome = true) :
    (publishSlotProgram t o i exit site xs).isSome = true := by
  induction xs with
  | nil => rfl
  | cons first rest ih =>
    cases head : lowerSegment t o i exit site first
    · have contradiction := ops first (by simp)
      simp [head] at contradiction
    · have tail := ih (fun entry present => ops entry (by simp [present]))
      cases restEmission : publishSlotProgram t o i exit site rest <;>
        simp_all [publishSlotProgram]

private theorem expectedProgram_supported (t : IA64FpPublication.Tail) (s : IA64Slot.State)
    (o : AluSlotOptions) (i : IA64Tcg.Slot) (faulting : Prop) [Decidable faulting]
    (banks : List IA64FpPublication.LocalOp) (payload : List Result)
    (exit : ExitOptions) (site : Nat) :
    (publishSlotProgram t o i exit site (expectedProgram s o i faulting banks payload)).isSome = true := by
  apply available
  let supported (item : Segment Result) : Prop := (lowerSegment t o i exit site item).isSome = true
  have pre : supported (.common (featurePrelude o i)) := by
    simpa [supported, lowerSegment, IA64FpPublication.publish_common] using
      featurePrelude_supported t.shared o i exit site
  have post : supported (.common (featureCompletion s o i)) := by
    simpa [supported, lowerSegment, IA64FpPublication.publish_common] using
      featureCompletion_supported t.shared s o i exit site
  have fault : supported (.common (featureFault i 2)) := rfl
  have bankSupported (steps : List IA64FpPublication.LocalOp) : supported (.fp steps) := by
    simpa [supported, lowerSegment] using IA64FpPublication.publish_fp t o i exit site steps
  intro opStep member
  simp only [expectedProgram, List.mem_cons] at member
  rcases member with rfl | issue
  · exact pre
  cases qual : o.facts.predicate
  all_goals
    first
    | (rename_i q; cases q)
    | skip
  all_goals
    by_cases zero : i.qp = 0 <;> by_cases bad : faulting <;>
      simp only [predicateGateSpec, qual, zero, bad, if_true, if_false, List.append_nil, List.cons_append,
        List.nil_append, List.mem_cons, List.not_mem_nil, or_false] at issue
  all_goals
    repeat
      first
      | (subst opStep; first | exact post | exact fault | exact bankSupported _ | rfl)
      | rcases issue with issue | issue

def cBundle (s : IA64Slot.State) (o : AluSlotOptions) (f : Context) (host : IA64HelperEmitters.Host)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode) (low high ip : Word)
    (index : BitVec 2) : Option (List (SlotPublished Published)) :=
  let wire := decoder op low high ip index
  let i := emittedRecord wire
  if wire.getLsbD 394 then
    publishSlotProgram (IA64FpPublication.cTail host abi) o i exit site
      (cSlot s o f host abi site op i (regs wire))
  else none

def expectedBundle (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode) (low high ip : Word)
    (index : BitVec 2) : Option (List (SlotPublished Published)) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm op) low high ip index
  let i := emittedRecord wire
  if wire.getLsbD 394 then
    publishSlotProgram (IA64FpPublication.expectedTailBuilder abi) o i exit site
      (expectedSlot s o f abi site op i (regs wire))
  else none

theorem bundlePublication (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2) :
    cBundle s o f host abi exit site op low high ip index =
      expectedBundle s o f abi exit site op low high ip index ∧
    (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm op) low high index →
      (cBundle s o f host abi exit site op low high ip index).isSome = true) := by
  have same : cBundle s o f host abi exit site op low high ip index =
      expectedBundle s o f abi exit site op low high ip index := by
    simp only [cBundle, expectedBundle, (decoder_matches op low high ip index).1,
      IA64FpPublication.tail_matches, slot_match]
  refine ⟨same, ?_⟩
  intro admissible
  have existsWire := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (encodingForm op) low high ip index).mpr admissible
  simp only [same, expectedBundle, existsWire, if_true]
  exact expectedProgram_supported _ _ _ _ _ _ _ _ _

end IA64FpBitwise
