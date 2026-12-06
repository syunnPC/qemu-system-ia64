/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Movl
open FullDecodeSpec FullDecodeImplementation IA64Alu IA64Alu.ValueEffects
open IA64GenericTail (Abi ExitOptions)
open IA64Alu.I29Effects (executeChosen selectedIssue valuesOnly)

private def immediate (d : IA64Tcg.Slot) (_ : Values) : Word := d.imm
private def clearNaT (_ : IA64Tcg.Slot) (_ : Values) : Bool := false

private theorem immediateBody (o : AluSlotOptions) (d : IA64Tcg.Slot) (v : Values)
    (live : d.dst ≠ 0) (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v (moveSpec o d) = some next ∧
      visible next =
        (fun r => if r = d.dst then immediate d v else v (.gr r),
         fun r => if r = d.dst then clearNaT d v else natBit v r) := by
  let staged := write d.imm v (.gr d.dst)
  have nats (r : AluGR) : natBit staged r = natBit v r :=
    natStorageNotGR r _ v _
  have cache : recordedFact (packedNaTFactSpec o.masksClear o.masksSet d.dst) (natBit staged d.dst) := by
    rw [nats]
    exact sound d.dst
  obtain ⟨next, done, effect⟩ := executePackedKnown o.valueCaps o.masksDirty d.dst staged
    (packedNaTFactSpec o.masksClear o.masksSet d.dst) false live cache
  refine ⟨next, ?_, ?_⟩
  · simp only [moveSpec, if_neg live, List.singleton_append, execute, operate, Option.bind, readConst]
    exact done
  · simp [immediate, clearNaT, effect, nats, staged, write]

def immediateFamily : Prop :=
  longBundleEncoding .movl 4 ((6#64 <<< 60#64) ||| (1#64 <<< 29#64)) 1 ∧
  ∀ (s : IA64Slot.State) (o : AluSlotOptions) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (low high ip : Word) (index : BitVec 2)
    (v : Values) (sof : BitVec 8),
    let d := architectural low high ip
    let pub := publishSlot (expectedTail abi) o leave site
    longBundleEncoding .movl low high index →
    predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    ∃ pre body post : List PublishedAluOp,
      cPublished s o host abi leave site low high ip index = some (pre ++ body ++ post) ∧
      pub (featurePrelude o d) = some pre ∧
      pub (normalIssueSpec o d (moveSpec o d)) = some body ∧
      pub (mlxTail s o d (decide (templateBits low = 5))) = some post ∧
      executeChosen v (selectedIssue d o (ScalarEffects.qualifier v d) sof) (valuesOnly body) =
        some (NormalScalarEffects.reference immediate clearNaT d v sof) ∧
      skipsX low high ip = true

theorem immediateComplete : immediateFamily := by
  constructor
  · simp [longBundleEncoding, templateBits, slotBits, longEncoding, mlx]
  · intro s o host abi leave site low high ip index v sof
    dsimp only
    intro legal facts frame nats
    let d := architectural low high ip
    let pub := publishSlot (expectedTail abi) o leave site
    let pre := featurePrelude o d
    let issue := normalIssueSpec o d (moveSpec o d)
    let post := mlxTail s o d (decide (templateBits low = 5))
    have source := publication s o host abi leave site low high ip index legal
    have factor : architecturalPublished s o abi leave site low high ip = do
        let before ← pub pre
        let body ← pub issue
        let after ← pub post
        return before ++ body ++ after := by
      change pub (pre ++ issue ++ post) = _
      unfold pub
      rw [List.append_assoc, I29Effects.publish_append_eq, I29Effects.publish_append_eq]
      simp only [Option.bind_assoc, List.append_assoc]
      cases publishSlot (expectedTail abi) o leave site pre <;>
        cases publishSlot (expectedTail abi) o leave site issue <;>
        cases publishSlot (expectedTail abi) o leave site post <;> rfl
    have present := source.2
    rw [source.1, factor] at present
    cases first : pub pre
    · simp [first, Option.bind] at present
    · rename_i before
      cases middle : pub issue
      · simp [first, middle, Option.bind] at present
      · rename_i body
        cases last : pub post
        · simp [first, middle, last, Option.bind] at present
        · rename_i after
          refine ⟨before, body, after, ?_, first, middle, last, ?_, decodedSkipsX _ _ _ _ legal⟩
          · rw [source.1, factor, first, middle, last]
            rfl
          · exact NormalScalarEffects.normalIssueEffect o d v sof immediate clearNaT _
              (fun live => immediateBody o d v live nats) facts frame abi leave site body middle

end IA64Movl
