/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64GetfPublication

open IA64Alu FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

def format (op : Opcode) : Form :=
  .fpTransfer 4 (match op with
    | .GETF_D => 31 | .GETF_S => 30 | .GETF_SIG => 28 | .GETF_EXP => 29)

private def decode : Opcode → Word → Word → Word → BitVec 2 → Observation
  | .GETF_D => bundleGETF_D | .GETF_S => bundleGETF_S
  | .GETF_SIG => bundleGETF_SIG | .GETF_EXP => bundleGETF_EXP

private theorem assigned (op : Opcode) (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format op) low high index) :
    decode op low high ip index =
      aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high ip index := by
  cases op
  · exact GETF_D_assigned _ _ _ _ encoding
  · exact GETF_S_assigned _ _ _ _ encoding
  · exact GETF_SIG_assigned _ _ _ _ encoding
  · exact GETF_EXP_assigned _ _ _ _ encoding

structure Context where
  banks : IA64FpPublication.Cache
  cache : IA64FpBitwise.Cache
  caps : IA64FpBitwise.Capabilities

private def cBanks (f : Context) (r : BitVec 7) : List IA64FpPublication.LocalOp :=
  let sets := IA64FpPublication.cBank r
  IA64FpPublication.cDisabledOps sets f.banks.enabled ++
    IA64FpPublication.cRotationOps sets f.banks.rotatingSynced

private def bankSpec (f : Context) (r : BitVec 7) : List IA64FpPublication.LocalOp :=
  let sets := IA64FpPublication.referenceBank r
  IA64FpPublication.referenceDisabledOps sets f.banks.enabled ++
    IA64FpPublication.referenceRotationOps sets f.banks.rotatingSynced

private theorem banks_match (f : Context) (r : BitVec 7) : cBanks f r = bankSpec f r := by
  simp only [cBanks, bankSpec, IA64FpPublication.bank_matches, IA64FpPublication.disabled_match,
    IA64FpPublication.rotation_match]

private abbrev Piece := IA64FpBitwise.Segment Published

private def cProgram (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot) (f : Context)
    (r : BitVec 7) (payload : List Published) : List Piece :=
  let pre := IA64FpBitwise.Segment.common (cFeaturePrelude o d)
  let tail := IA64FpBitwise.Segment.common (cFeatureCompletion s o d)
  let frame := IA64FpBitwise.Segment.common ((cFrameOps d.dst o.facts.checkedSof o.cachedSof d.ip d.raw
    (BitVec.ofNat 32 d.ri.val)).map .frame)
  let issued := [frame, .fp (cBanks f r), .body payload]
  pre :: match cPredicateGate d.qp o.facts.predicate with
    | .nullified => [tail]
    | .direct => issued ++ [tail]
    | .skipWhen sense qp => [.common [.predicateBranch sense qp]] ++ issued ++ [.common [.afterPredicate], tail]

private def expectedProgram (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot) (f : Context)
    (r : BitVec 7) (payload : List Published) : List Piece :=
  let pre := IA64FpBitwise.Segment.common (featurePrelude o d)
  let tail := IA64FpBitwise.Segment.common (featureCompletion s o d)
  let frame := IA64FpBitwise.Segment.common ((frameOpsSpec d.dst o.facts.checkedSof o.cachedSof d.ip d.raw
    (BitVec.ofNat 32 d.ri.val)).map .frame)
  let issued := [frame, .fp (bankSpec f r), .body payload]
  pre :: match predicateGateSpec d.qp o.facts.predicate with
    | .nullified => [tail]
    | .direct => issued ++ [tail]
    | .skipWhen sense qp => .common [.predicateBranch sense qp] ::
        (issued ++ [.common [.afterPredicate], tail])

private theorem program_matches (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (f : Context) (r : BitVec 7) (body : List Published) :
    cProgram s o d f r body = expectedProgram s o d f r body := by
  simp only [cProgram, expectedProgram, featurePrelude_match, featureCompletion_match,
    predicateGate_match, frameOps_match, banks_match, List.singleton_append]
  split <;> rfl

private theorem expectedProgram_supported (t : IA64FpPublication.Tail) (s : IA64Slot.State)
    (o : AluSlotOptions) (d : IA64Tcg.Slot) (exit : ExitOptions) (site : Nat)
    (f : Context) (r : BitVec 7) (body : List Published) :
    (IA64FpBitwise.publishSlotProgram t o d exit site (expectedProgram s o d f r body)).isSome = true := by
  apply IA64FpBitwise.available
  let supported (item : Piece) : Prop := (IA64FpBitwise.lowerSegment t o d exit site item).isSome = true
  have pre : supported (.common (featurePrelude o d)) := by
    simpa [supported, IA64FpBitwise.lowerSegment, IA64FpPublication.publish_common] using
      featurePrelude_supported t.shared o d exit site
  have post : supported (.common (featureCompletion s o d)) := by
    simpa [supported, IA64FpBitwise.lowerSegment, IA64FpPublication.publish_common] using
      featureCompletion_supported t.shared s o d exit site
  have frame : supported (.common ((frameOpsSpec d.dst o.facts.checkedSof o.cachedSof d.ip
      d.raw (BitVec.ofNat 32 d.ri.val)).map .frame)) := by
    have item := publishes t.shared o exit site _ (frameSupported t.shared o exit site
      d.dst d.ip d.raw (BitVec.ofNat 32 d.ri.val))
    simpa [supported, IA64FpBitwise.lowerSegment, IA64FpPublication.publish_common] using item
  have banks : supported (.fp (bankSpec f r)) := by
    simpa [supported, IA64FpBitwise.lowerSegment] using
      IA64FpPublication.publish_fp t o d exit site (bankSpec f r)
  intro item present
  simp only [expectedProgram, List.mem_cons] at present
  rcases present with rfl | issue
  · exact pre
  cases qual : o.facts.predicate with
  | none =>
    by_cases zero : d.qp = 0 <;>
      simp only [predicateGateSpec, qual, zero, if_true, if_false, List.append_nil, List.cons_append,
        List.nil_append, List.mem_cons, List.not_mem_nil, or_false] at issue
    · rcases issue with rfl | rfl | rfl | rfl
      · exact frame
      · exact banks
      · rfl
      · exact post
    · rcases issue with rfl | rfl | rfl | rfl | rfl | rfl
      · rfl
      · exact frame
      · exact banks
      · rfl
      · rfl
      · exact post
  | some known =>
    cases known <;>
      simp only [predicateGateSpec, qual, if_true, if_false, List.append_nil, List.cons_append,
        List.nil_append, List.mem_cons, List.not_mem_nil, or_false] at issue
    · subst item
      exact post
    · rcases issue with rfl | rfl | rfl | rfl
      · exact frame
      · exact banks
      · rfl
      · exact post

def cBundle (s : IA64Slot.State) (o : AluSlotOptions) (f : Context) (host : IA64HelperEmitters.Host)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode) (low high ip : Word)
    (index : BitVec 2) : Option (List (IA64FpBitwise.SlotPublished Published)) :=
  let wire := decode op low high ip index
  let d := emittedRecord wire
  let r : BitVec 7 := wire.extractLsb' 202 7
  if wire.getLsbD 394 then
    let body := cPublished host abi (site + 8) f.caps f.cache o d.dst r op
    IA64FpBitwise.publishSlotProgram (IA64FpPublication.cTail host abi) o d exit site
      (cProgram s o d f r body)
  else none

def expectedBundle (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode) (low high ip : Word)
    (index : BitVec 2) : Option (List (IA64FpBitwise.SlotPublished Published)) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high ip index
  let d := emittedRecord wire
  let r : BitVec 7 := wire.extractLsb' 202 7
  let body := expectedPublished abi (site + 8) f.caps f.cache o d.dst r op
  IA64FpBitwise.publishSlotProgram (IA64FpPublication.expectedTailBuilder abi) o d exit site
    (expectedProgram s o d f r body)

theorem bundlePublication (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode)
    (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format op) low high index) :
    cBundle s o f host abi exit site op low high ip index =
      expectedBundle s o f abi exit site op low high ip index ∧
      (cBundle s o f host abi exit site op low high ip index).isSome = true := by
  have mark := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (format op) low high ip index).mpr encoding
  have eq : cBundle s o f host abi exit site op low high ip index =
      expectedBundle s o f abi exit site op low high ip index := by
    simp only [cBundle, expectedBundle, assigned op _ _ _ _ encoding, mark, if_true,
      publication, IA64FpPublication.tail_matches, program_matches]
  exact ⟨eq, eq.symm ▸ expectedProgram_supported _ _ _ _ _ _ _ _ _⟩

end IA64GetfPublication
