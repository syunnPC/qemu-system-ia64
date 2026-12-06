/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Compare

open IA64Alu FullDecodeSpec FullDecodeImplementation

abbrev Published := Sum PublishedAluOp Operation

def inputFromWire (wire : Observation) : SlotInput :=
  let i := emittedRecord wire
  ⟨i, ⟨i.r2, i.r3, i.imm, (wire.extractLsb' 186 6).toFin, (wire.extractLsb' 178 6).toFin⟩,
    wire.getLsbD 12⟩

def cBundleSlot (s : IA64Slot.State) (o : AluSlotOptions) (signed : Nat → Bool)
    (tag : Opcode) (low high ip : Word) (index : BitVec 2) : Option (List SlotOp) :=
  let wire := decoder tag low high ip index
  if wire.getLsbD 394 then
    some (cCompareSlot s o ⟨o.valueCaps, signed, o.masksClear, o.masksSet⟩ tag (inputFromWire wire))
  else none

def referenceBundle (s : IA64Slot.State) (o : AluSlotOptions) (signed : Nat → Bool)
    (tag : Opcode) (low high ip : Word) (index : BitVec 2) : Option (List SlotOp) :=
  let layout := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format tag) low high ip index
  if layout.getLsbD 394 then
    some (expectedCompareSlot s o ⟨o.valueCaps, signed, o.masksClear, o.masksSet⟩ tag (inputFromWire layout))
  else none

theorem compareDecode_matches (s : IA64Slot.State) (o : AluSlotOptions) (signed : Nat → Bool)
    (tag : Opcode) (active : selected tag) (low high ip : Word) (index : BitVec 2) :
    cBundleSlot s o signed tag low high ip index = referenceBundle s o signed tag low high ip index := by
  simp only [cBundleSlot, referenceBundle, (fullDecode tag active low high ip index).1, compareSlot_matches]

private def publishOne (t : TailBuilder) (o : AluSlotOptions) (exit : IA64GenericTail.ExitOptions)
    (site : Nat) : SlotOp → Option (List Published)
  | .inr operation => some [.inr operation]
  | .inl operation => (lowerSlotOp t o exit site operation).map (List.map .inl)

def publish (t : TailBuilder) (o : AluSlotOptions) (exit : IA64GenericTail.ExitOptions)
    (site : Nat) : List SlotOp → Option (List Published)
  | [] => some []
  | step :: rest => do
    let head ← publishOne t o exit site step
    let tail ← publish t o exit site rest
    return head ++ tail

private theorem publishControl (t : TailBuilder) (o : AluSlotOptions)
    (exit : IA64GenericTail.ExitOptions) (site : Nat) (operations : List AluSlotOp) :
    publish t o exit site (control operations) =
      (publishSlot t o exit site operations).map (List.map Sum.inl) := by
  induction operations with
  | nil => rfl
  | cons step rest ih =>
    change publish t o exit site (.inl step :: control rest) = _
    simp only [publish, publishOne, ih, publishSlot]
    cases (lowerSlotOp t o exit site step) <;> cases (publishSlot t o exit site rest) <;>
      simp [List.map_append]

private theorem publishAppend (t : TailBuilder) (o : AluSlotOptions) (exit : IA64GenericTail.ExitOptions)
    (site : Nat) (head tail : List SlotOp) (left : (publish t o exit site head).isSome = true)
    (right : (publish t o exit site tail).isSome = true) :
    (publish t o exit site (head ++ tail)).isSome = true := by
  induction head with
  | nil => exact right
  | cons step rest ih =>
    cases h : publishOne t o exit site step <;> cases n : publish t o exit site rest <;>
      simp_all [publish, List.cons_append]
    cases m : publish t o exit site (rest ++ tail) <;> simp_all

private theorem publishData (t : TailBuilder) (o : AluSlotOptions) (exit : IA64GenericTail.ExitOptions)
    (site : Nat) (operations : List Operation) :
    publish t o exit site (data operations) = some (operations.map (Sum.inr : Operation → Published)) := by
  induction operations with
  | nil => rfl
  | cons step rest ih =>
    change publish t o exit site (.inr step :: data rest) = _
    simp only [publish, publishOne, ih, Option.bind_some, List.singleton_append, List.map_cons]
    rfl

private theorem predicateSlotPublishes (t : TailBuilder) (s : IA64Slot.State) (o : AluSlotOptions)
    (i : SlotInput) (payload : List Operation) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    (publish t o exit site (expectedPredicateSlot s o i payload)).isSome = true := by
  have pre : (publish t o exit site (control (featurePrelude o i.common))).isSome = true := by
    rw [publishControl]
    simpa using featurePrelude_supported t o i.common exit site
  have finish : (publish t o exit site (control (featureCompletion s o i.common))).isSome = true := by
    rw [publishControl]
    simpa using featureCompletion_supported t s o i.common exit site
  have err : (publish t o exit site (control (featureFault i.common 2))).isSome = true := rfl
  have values (ops : List Operation) : (publish t o exit site (data ops)).isSome = true := by
    rw [publishData]
    rfl
  have app := publishAppend t o exit site
  rcases fields : rememberedQualifier i o.facts.predicate with ⟨copy, read⟩
  simp only [expectedPredicateSlot, fields, List.append_assoc]
  split
  · exact app _ _ pre (app _ _ (values _) err)
  · apply app _ _ pre
    apply app _ _ (values copy)
    apply app _ _ (values _)
    split
    · exact finish
    · split
      · exact err
      · exact app _ _ (values _) finish
    · apply app _ _ (by rfl)
      apply app _ _ _ (app _ _ (by rfl) finish)
      split
      · exact err
      · exact values _

private theorem referencePublishes (t : TailBuilder) (s : IA64Slot.State) (o : AluSlotOptions)
    (ctx : Context) (tag : Opcode) (i : SlotInput) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    (publish t o exit site (expectedCompareSlot s o ctx tag i)).isSome = true :=
  predicateSlotPublishes t s o i (expectedCompareBody ctx tag i.data) exit site

theorem comparePublication (tag : Opcode) (active : selected tag) (s : IA64Slot.State)
    (o : AluSlotOptions) (signed : Nat → Bool) (low high ip : Word) (index : BitVec 2)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi)
    (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let actual := (cBundleSlot s o signed tag low high ip index).bind (publish (sourceTail host abi) o exit site)
    let expected := (referenceBundle s o signed tag low high ip index).bind (publish (expectedTail abi) o exit site)
    actual = expected ∧
      (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format tag) low high index →
        actual.isSome = true) := by
  have equal := compareDecode_matches s o signed tag active low high ip index
  dsimp only
  rw [equal, sourceTail_matches]
  refine ⟨rfl, ?_⟩
  intro assigned
  have present := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (format tag) low high ip index).mpr assigned
  simpa only [referenceBundle, present, if_true, Option.bind_some] using
    referencePublishes (expectedTail abi) s o ⟨o.valueCaps, signed, o.masksClear, o.masksSet⟩ tag
      (inputFromWire (aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format tag) low high ip index)) exit site

end IA64Compare
