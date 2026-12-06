/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

def natWord (v : Values) (r : AluGR) : Word := if natBit v r then 1#64 else 0#64

private theorem lowBitWord (word : Word) (pos : Fin 64) :
    (word >>> BitVec.ofNat 64 pos.val) &&& 1#64 =
      if word.getLsbD pos.val then 1#64 else 0#64 := by
  have count : (BitVec.ofNat 64 pos.val).toNat = pos.val := by
    simp [Nat.mod_eq_of_lt (show pos.val < 2^64 by have := pos.isLt; omega)]
  apply BitVec.eq_of_getLsbD_eq
  intro i range
  have shift := BitVec.getLsbD_ushiftRight word pos.val i
  change (word >>> (BitVec.ofNat 64 pos.val).toNat &&& 1#64).getLsbD i = _
  rw [count, BitVec.getLsbD_and, shift]
  cases i with
  | zero => cases h : word.getLsbD pos.val <;> simp [← BitVec.getLsbD_eq_getElem, h]
  | succ i => cases h : word.getLsbD pos.val <;> simp [← BitVec.getLsbD_eq_getElem, h]

private theorem natTemporaryOutput (n : Nat) :
    ∀ w, ValueArgument.natTemporary n ≠ .constant w ∧
      ValueArgument.natTemporary n ≠ .immediate w := by simp

theorem packedReadResult (caps : ValueCapabilities) (v : Values) (r : AluGR) (fresh : Nat) :
    let (ops, source) := packedReadSpec r fresh
    ∃ after, execute v (emitPacked caps ops) = some after ∧
      read after (bindNaTArg source) = natWord v r ∧
      ∀ arg, arg ≠ .natTemporary fresh → after arg = v arg := by
  by_cases zero : r = 0
  · simp [packedReadSpec, zero, emitPacked, execute, bindNaTArg, natWord, natBit, read]
  · simp only [packedReadSpec, if_neg zero, emitPacked, List.flatMap_cons, List.flatMap_nil,
      List.append_nil, Function.comp_apply, bindNaTOp, bindNaTArg, bank, position, sequence]
    let arg := ValueArgument.natTemporary fresh
    let q := bankArg r
    let offset := BitVec.ofNat 64 (bitIndex r).val
    let shifted := write (v q >>> offset) v arg
    have shift : execute v (irValueSpec caps (.shri, [arg, q, .immediate offset])) =
        some shifted := by
      simp only [irValueSpec, zeroFold]
      split
      · rename_i isZero
        rw [moveValue v arg q (natTemporaryOutput fresh), readPacked]
        dsimp only [shifted]
        rw [isZero]
        rfl
      · rfl
    change ∃ after, (execute v (irValueSpec caps (.shri, [arg, q, .immediate offset]))).bind
        (fun start => execute start (irValueSpec caps (.andi, [arg, arg, .immediate 1#64]))) =
        some after ∧ read after arg = natWord v r ∧ ∀ other, other ≠ arg → after other = v other
    rw [shift]
    simp only [Option.bind]
    have low := immediateAndValue caps shifted arg arg 1#8 (natTemporaryOutput fresh)
    change execute shifted (irValueSpec caps (.andi, [arg, arg, .immediate 1#64])) =
      some (write (read shifted arg &&& 1#64) shifted arg) at low
    rw [low]
    have get : read shifted arg = (v q >>> offset) := getWritten _ _ _
    refine ⟨write (natWord v r) v arg, ?_, getWritten _ _ _, fun other h => retain _ _ _ _ h⟩
    rw [get, overwrite]
    simp only [natWord, natBit, if_neg zero]
    rw [lowBitWord]

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

def sdNatOr (v : Values) (dst left right : AluGR) : Visible :=
  (fun r => v (.gr r), fun r => if r = dst then natBit v left || natBit v right else natBit v r)

private theorem dirtyNatOr (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst left right : AluGR) (v : Values)
    (same : natBit v dst = (natBit v left || natBit v right)) :
    ∃ after, execute v (emitPacked caps (dirtySpec dirty dst)) = some after ∧
      visible after = sdNatOr v dst left right := by
  obtain ⟨next, done, grs, nats, _⟩ := dirtyPrefix caps dirty dst v
  refine ⟨next, done, ?_⟩
  have view : visible next = visible v := Prod.ext (funext grs) (funext nats)
  rw [view]
  exact unchangedNatView v dst _ same

private theorem packedMergeSelect (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst src : AluGR) (v : Values) (live : dst ≠ 0) (sourceLive : src ≠ 0) :
    let selected := PackedNaTArg.temp 0
    ∃ next, execute v (emitPacked caps (dirtySpec dirty dst ++
       [.ori selected (bank dst) (bit dst), .testSelect (bank dst) (bank src) (bit src)
          selected (bank dst)])) = some next ∧
      visible next = sdNatOr v dst dst src := by
  dsimp only
  obtain ⟨start, dirtyDone, grs, nats, packed⟩ := dirtyPrefix caps dirty dst v
  let value := read start (bankArg dst) ||| oneHot (bitIndex dst)
  let staged := write value start (.natTemporary 0)
  let chosen := if natBit v src then value else start (bankArg dst)
  let next := write chosen staged (bankArg dst)
  refine ⟨next, ?_, ?_⟩
  · rw [emitPackedAppend, sequence, dirtyDone]
    simp only [Option.bind, emitPacked, List.flatMap_cons, List.flatMap_nil, List.append_nil,
      Function.comp_apply, bindNaTOp, bindNaTArg, bank]
    rw [sequence]
    change ((execute start (irValueSpec caps (.ori, [.natTemporary 0, bankArg dst,
      .immediate (oneHot (bitIndex dst))]))).bind fun vals =>
      execute vals (irValueSpec caps (.select .tstne, [bankArg dst, bankArg src,
        .constant (oneHot (bitIndex src)), .natTemporary 0, bankArg dst]))) = _
    rw [executeOr, Option.bind]
    have test := packedReadMask (start (bankArg src)) (bitIndex src)
    simp only [irValueSpec, one, execute, operate, Option.bind, readPacked, readConst,
      next, staged, chosen, value]
    have known : natBit v src = (start (bankArg src)).getLsbD (bitIndex src).val := by
      rw [← nats src, natBit, if_neg sourceLive]
    change _ = some (write (if natBit v src then value else start (bankArg dst)) staged (bankArg dst))
    have testNat : start (bankArg src) &&& oneHot (bitIndex src) ≠ 0 ↔
        natBit v src = true := by rw [known]; exact test
    by_cases t : natBit v src = true
    · have mask := testNat.mpr t
      simp [t, mask, staged, value, read, write, bankArg] at *
      all_goals simp [mask]
    · have mask : start (bankArg src) &&& oneHot (bitIndex src) = 0 := by
        exact Classical.not_not.mp (fun h => t (testNat.mp h))
      simp [t, mask, staged, value, read, write, bankArg] at *
      all_goals simp [mask]
  · have preserve : visible staged = visible v := by
      apply Prod.ext
      · funext q
        simp [visible, staged, write, grs]
      · funext q
        change natBit staged q = natBit v q
        rw [← nats q]
        simp [natBit, staged, write, bankArg]
    cases source : natBit v src
    · have same : visible next = visible staged := by
        have sameValues : next = staged := by
          funext arg
          by_cases h : arg = bankArg dst
          · subst arg
            simp [next, chosen, source, staged, write, bankArg]
          · simp [next, write, h]
        rw [sameValues]
      rw [same, preserve]
      exact unchangedNatView v dst _ (by simp [source])
    · have same : next = backedNat staged dst true := by
        simp [next, chosen, backedNat, source, staged, value, read, write, bankArg]
      rw [same, writeNatView _ _ _ live]
      exact congrArg (fun vis : Visible =>
        (vis.1, fun r => if r = dst then true else vis.2 r)) preserve |>.trans (by simp [sdNatOr, source, visible])

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

private theorem unknownSourceLive (clear set : Nat → Word) (r : AluGR)
    (unknown : packedNaTFactSpec clear set r = .unknown) : r ≠ 0 := by
  intro zero
  simp [packedNaTFactSpec, zero] at unknown

theorem packedMergeResult (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst src : AluGR) (v : Values) (clear set : Nat → Word) (live : dst ≠ 0)
    (sound : soundFacts clear set v) :
    ∃ next, execute v (emitPacked caps (packedMerge (packedNaTFactSpec clear set) dst src dirty)) =
      some next ∧ visible next = sdNatOr v dst dst src := by
  have dstFact := goodFact _ _ (sound dst)
  have srcFact := goodFact _ _ (sound src)
  simp only [packedMerge, if_neg live]
  split
  · rename_i known
    apply dirtyNatOr
    rcases known with eq | fact
    · rw [eq, Bool.or_self]
    · rw [dstFact.2 fact, Bool.true_or]
  split
  · rename_i fact
    exact dirtyNatOr caps dirty dst dst src v (by rw [srcFact.1 fact, Bool.or_false])
  · rename_i fact
    obtain ⟨next, done, state⟩ :=
      executePackedKnown caps dirty dst v (packedNaTFactSpec clear set dst) true live (sound dst)
    refine ⟨next, done, ?_⟩
    simp [state, sdNatOr, srcFact.2 fact]
  · rename_i fact
    exact packedMergeSelect caps dirty dst src v live (unknownSourceLive clear set src fact)

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

private theorem natWordOr (v : Values) (a b : AluGR) :
    natWord v a ||| natWord v b = (if natBit v a || natBit v b then 1#64 else 0#64) := by
  unfold natWord
  cases natBit v a <;> cases natBit v b <;> rfl

private theorem readPackedPair (caps : ValueCapabilities) (v : Values)
    (a b : AluGR) (first second : Nat) (distinct : a = 0 ∨ first ≠ second) :
    let (opsA, sourceA) := packedReadSpec a first
    let (opsB, sourceB) := packedReadSpec b second
    ∃ next, execute v (emitPacked caps (opsA ++ opsB)) = some next ∧
      read next (bindNaTArg sourceA) = natWord v a ∧
      read next (bindNaTArg sourceB) = natWord v b ∧
      ∀ arg, arg ≠ .natTemporary first → arg ≠ .natTemporary second → next arg = v arg := by
  dsimp only
  obtain ⟨stage, ea, ra, pa⟩ := packedReadResult caps v a first
  obtain ⟨next, eb, rb, pb⟩ := packedReadResult caps stage b second
  change execute v (emitPacked caps (packedReadSpec a first).1) = some stage at ea
  change execute stage (emitPacked caps (packedReadSpec b second).1) = some next at eb
  change read stage (bindNaTArg (packedReadSpec a first).2) = natWord v a at ra
  change read next (bindNaTArg (packedReadSpec b second).2) = natWord stage b at rb
  refine ⟨next, ?_, ?_, ?_, fun arg h1 h2 => (pb arg h2).trans (pa arg h1)⟩
  · rw [emitPackedAppend, sequence, ea]
    exact eb
  · have different : bindNaTArg (packedReadSpec a first).2 ≠ .natTemporary second := by
      unfold packedReadSpec
      split
      · simp [bindNaTArg]
      · rename_i nonzero
        simp [bindNaTArg, distinct.resolve_left nonzero]
    rw [← ra]
    generalize bindNaTArg (packedReadSpec a first).2 = arg at different ⊢
    cases arg <;> simp only [read] <;> try exact pb _ different
  · rw [rb]
    simp only [natWord, natBit, bankArg, pa _ (by simp : ValueArgument.packedNaT _ ≠ .natTemporary first)]
end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

private theorem packedBinarySameBank (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst a b : AluGR) (v : Values) (clear set : Nat → Word)
    (live : dst ≠ 0) (liveA : a ≠ 0) (liveB : b ≠ 0) (same : bank a = bank b)
    (sound : soundFacts clear set v) :
    ∃ next, execute v (emitPacked caps (packedMaskedSpec (packedNaTFactSpec clear set dst)
      dst dirty (bank a) (bit a ||| bit b) 0)) = some next ∧
      visible next = sdNatOr v dst a b := by
  apply executeMaskedTest caps dirty dst v _ (bank a) _ 0
      (natBit v a || natBit v b) live (sound dst) (by intro n _; simp [bank, bindNaTArg])
  have bankEq : bankArg a = bankArg b := congrArg bindNaTArg same
  change (v (bankArg a) &&& (oneHot (bitIndex a) ||| oneHot (bitIndex b)) ≠ 0) ↔ _
  have disjunct (v s t : Word) : v &&& (s ||| t) ≠ 0 ↔ (v &&& s ≠ 0 ∨ v &&& t ≠ 0) := by
    bv_decide
  rw [disjunct, packedReadMask, bankEq, packedReadMask, ← bankEq]
  simp only [natBit, if_neg liveA, if_neg liveB, Bool.or_eq_true]
  rw [bankEq]

private theorem packedBinaryDistinct (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst a b : AluGR) (v : Values) (clear set : Nat → Word)
    (live : dst ≠ 0) (liveA : a ≠ 0) (liveB : b ≠ 0) (sound : soundFacts clear set v) :
    ∃ next, execute v (emitPacked caps (packedDistinctBanks (packedNaTFactSpec clear set dst)
      dst a b dirty)) = some next ∧ visible next = sdNatOr v dst a b := by
  let (opsA, outA) := packedReadSpec a 0
  let (opsB, outB) := packedReadSpec b 1
  obtain ⟨stage, pair, left, right, keep⟩ := readPackedPair caps v a b 0 1 (.inr (by decide))
  have outAed : (packedReadSpec a 0).2 = .temp 0 := by simp [packedReadSpec, liveA]
  have outBed : (packedReadSpec b 1).2 = .temp 1 := by simp [packedReadSpec, liveB]
  change read stage (bindNaTArg (packedReadSpec a 0).2) = natWord v a at left
  change read stage (bindNaTArg (packedReadSpec b 1).2) = natWord v b at right
  change execute v (emitPacked caps ((packedReadSpec a 0).1 ++ (packedReadSpec b 1).1)) =
    some stage at pair
  rw [outAed] at left
  rw [outBed] at right
  change read stage (.natTemporary 0) = natWord v a at left
  change read stage (.natTemporary 1) = natWord v b at right
  let merged := natBit v a || natBit v b
  let combined := write (if merged then 1#64 else 0#64) stage (.natTemporary 0)
  have valueExec : execute stage (emitPacked caps [.or (.temp 0) (.temp 0) (.temp 1)]) =
      some combined := by
    change some (write (read stage (.natTemporary 0) ||| read stage (.natTemporary 1))
      stage (.natTemporary 0)) = _
    rw [left, right, natWordOr]
  have keepNat (r : AluGR) : natBit combined r = natBit v r := by
    simp [natBit, bankArg, combined, write, keep]
  have present : recordedFact (packedNaTFactSpec clear set dst) (natBit combined dst) := by
    rw [keepNat]
    exact sound dst
  have mask : (read combined (bindNaTArg (.temp 0)) &&& 1#64 ≠ 0) ↔ merged = true := by
    cases h : merged <;> simp [h, bindNaTArg, read, combined, write]
  obtain ⟨next, maskedDone, views⟩ := executeMaskedTest caps dirty dst combined _
    (.temp 0) 1#64 2 merged live present (by intro n h; simp [bindNaTArg]; omega) mask
  refine ⟨next, ?_, ?_⟩
  · have lenA : (packedReadSpec a 0).1.length = 2 := by simp [packedReadSpec, liveA]
    have lenB : (packedReadSpec b 1).1.length = 2 := by simp [packedReadSpec, liveB]
    simp only [packedDistinctBanks, lenA, lenB, outAed, outBed, List.append_assoc] 
    change execute v (emitPacked caps ((packedReadSpec a 0).1 ++
      ((packedReadSpec b 1).1 ++ ([.or (.temp 0) (.temp 0) (.temp 1)] ++
      packedMaskedSpec (packedNaTFactSpec clear set dst) dst dirty (.temp 0) 1#64 2)))) = _
    rw [← List.append_assoc (packedReadSpec a 0).1, emitPackedAppend, sequence, pair]
    simp only [Option.bind]
    rw [emitPackedAppend, sequence, valueExec]
    exact maskedDone
  · rw [views]
    apply Prod.ext
    · funext r
      simp [sdNatOr, combined, write, keep]
    · funext r
      dsimp only [sdNatOr]
      rw [keepNat]

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

private theorem unaryPackedOr (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst a b : AluGR) (v : Values) (clear set : Nat → Word) (live : dst ≠ 0)
    (sound : soundFacts clear set v) (value : (natBit v a || natBit v b) = natBit v b) :
    ∃ next, execute v (emitPacked caps (packedUnary (packedNaTFactSpec clear set) dst b dirty)) =
      some next ∧ visible next = sdNatOr v dst a b := by
  simpa only [ordinaryPackedNaTSpec, sdCopy, sdNatOr, value] using
    unaryNaTCopy caps dirty dst b a v clear set live sound

private theorem orCommView (v : Values) (dst a b : AluGR) :
    sdNatOr v dst a b = sdNatOr v dst b a := by simp [sdNatOr, Bool.or_comm]

private theorem packedBinaryResult (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst a b : AluGR) (v : Values) (clear set : Nat → Word) (live : dst ≠ 0)
    (sound : soundFacts clear set v) :
    ∃ next, execute v (emitPacked caps (packedBinary (packedNaTFactSpec clear set) dst a b dirty)) =
      some next ∧ visible next = sdNatOr v dst a b := by
  have clearA := (goodFact _ _ (sound a)).1
  have clearB := (goodFact _ _ (sound b)).1
  have setA := (goodFact _ _ (sound a)).2
  have setB := (goodFact _ _ (sound b)).2
  have knownSet (h : (natBit v a || natBit v b) = true) :
      ∃ next, execute v (emitPacked caps (packedClearSetSpec true (packedNaTFactSpec clear set dst)
        dst dirty)) = some next ∧ visible next = sdNatOr v dst a b := by
    simpa only [sdNatOr, h] using executePackedKnown caps dirty dst v _ true live (sound dst)
  simp only [packedBinary, if_neg live]
  split
  · rename_i fact
    exact knownSet (by simp [setA fact])
  · have yes := setB (by assumption)
    exact knownSet (by simp [yes])
  · have no := clearA (by assumption)
    exact unaryPackedOr caps dirty dst a b v clear set live sound (by simp [no])
  · have no := clearB (by assumption)
    rw [orCommView v dst a b]
    exact unaryPackedOr caps dirty dst b a v clear set live sound (by simp [no])
  · rename_i factA factB
    have liveA := unknownSourceLive clear set a factA
    have liveB := unknownSourceLive clear set b factB
    split
    · rename_i shared
      exact packedBinarySameBank caps dirty dst a b v clear set live liveA liveB shared sound
    · exact packedBinaryDistinct caps dirty dst a b v clear set live liveA liveB sound

theorem ordinaryBinaryNaT (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst a b : AluGR) (v : Values) (clear set : Nat → Word) (live : dst ≠ 0)
    (sound : soundFacts clear set v) :
    ∃ next, execute v (emitPacked caps (ordinaryPackedNaTSpec (.binary .optimized .left .right)
      dst a b clear set dirty)) = some next ∧ visible next = sdNatOr v dst a b := by
  simp only [ordinaryPackedNaTSpec, if_neg live]
  split
  · rename_i eq
    subst b
    exact unaryPackedOr caps dirty dst a a v clear set live sound (by simp)
  split
  · rename_i alias
    subst a
    exact packedMergeResult caps dirty dst b v clear set live sound
  split
  · rename_i alias
    subst b
    rw [orCommView v dst a dst]
    exact packedMergeResult caps dirty dst a v clear set live sound
  · exact packedBinaryResult caps dirty dst a b v clear set live sound

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

private theorem commitPackedNaT (caps : ValueCapabilities) (dst : AluGR)
    (qp : IA64Tcg.Predicate) (v : Values) (source : PackedNaTArg) (data : Bool)
    (dataCorrect : read v (bindNaTArg source) = if data then 1#64 else 0#64)
    (dstLive : dst ≠ 0) (isStatic : dst.val < 32) :
    ∃ next,
      execute v (emitPacked caps [.deposit (.temp 0) (.word 0) source dst.val,
                                  .conditionalWrite qp (.temp 0)]) = some next ∧
      visible next =
        (fun r => v (.gr r), fun r => if r = dst ∧ v (.pr qp) ≠ 0#64
            then data else natBit v r) := by
  have bankEq : bankArg dst = .packedNaT 0 := by
    simp [bankArg, Nat.div_eq_of_lt (show dst.val < 64 by omega)]
  have bitEq : (bitIndex dst).val = dst.val := by
    simp [bitIndex, Nat.mod_eq_of_lt (show dst.val < 64 by omega)]
  have pos : (BitVec.ofNat 64 dst.val).toNat = dst.val := by
    simp [Nat.mod_eq_of_lt (show dst.val < 2^64 by omega)]
  let staged := write ((backedNat v dst data) (bankArg dst)) v (.natTemporary 0)
  let next := if v (.pr qp) = 0#64 then staged else backedNat staged dst data
  refine ⟨next, ?_, ?_⟩
  · simp only [emitPacked, List.flatMap_cons, List.flatMap_nil, List.append_nil,
      Function.comp_apply, bindNaTOp, bindNaTArg, irValueSpec, one, execute, operate,
      Option.bind_some, readConst, readPacked, pos, dataCorrect]
    have insert :
        (read v (.packedNaT 0) &&& ~~~(1#64 <<< BitVec.ofNat 64 dst.val)) |||
          (((if data then 1#64 else 0#64) &&& 1#64) <<< BitVec.ofNat 64 dst.val) =
        (backedNat v dst data) (bankArg dst) := by
      have duplicate (x mask : Word) : (x &&& ~~~mask) ||| mask = x ||| mask := by bv_decide
      cases data <;> simp [backedNat, write, bankEq, oneHot, clearMask, bitEq, duplicate, pos, ValueEffects.read]
    -- The deposit writes the fresh temporary before movcond reads it. The
    -- original packed word remains available as movcond's false operand.
    change execute v [⟨.deposit, [.natTemporary 0, .packedNaT 0, bindNaTArg source,
        .immediate (BitVec.ofNat 64 dst.val), .immediate 1#64]⟩,
        ⟨.movcond .ne, [.packedNaT 0, .pr qp, .constant 0,
          .natTemporary 0, .packedNaT 0]⟩] = some next
    simp only [execute, operate, Option.bind, readConst, readPacked, dataCorrect]
    have len : (1#64 <<< 1#64) - 1#64 = 1#64 := by decide
    rw [len, insert]
    change some (write (if read staged (.pr qp) ≠ 0#64 then read staged (.natTemporary 0)
      else read staged (.packedNaT 0)) staged (.packedNaT 0)) = some next
    have predRead : read staged (.pr qp) = v (.pr qp) := by simp [ValueEffects.read, staged, write]
    have bankRead : read staged (.packedNaT 0) = v (.packedNaT 0) := by
      simp [ValueEffects.read, staged, write]
    have tempRead : read staged (.natTemporary 0) = (backedNat v dst data) (bankArg dst) :=
      getWritten _ _ _
    rw [predRead, bankRead, tempRead]
    by_cases q : v (.pr qp) = 0#64
    · simp only [next, q, if_true, not_true_eq_false, if_false, Option.some.injEq]
      funext arg
      simp only [write]
      by_cases eq : arg = .packedNaT 0 <;> simp [eq, staged, write]
    · rw [if_pos q, show next = backedNat staged dst data from if_neg q]
      simp [backedNat, bankEq, staged, write]
  · have keep : visible staged = visible v := by
      apply Prod.ext
      · funext r
        simp [visible, staged, write]
      · funext r
        simp [visible, natBit, bankArg, staged, write]
    by_cases pred : v (.pr qp) = 0#64
    · rw [show next = staged from if_pos pred, keep]
      simp [pred, visible]
    · rw [show next = backedNat staged dst data from if_neg pred, writeNatView _ _ _ dstLive]
      simpa [pred, visible] using congrArg (fun vis : Visible => (vis.1, fun r => if r = dst then data else vis.2 r)) keep

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

private theorem fastReadPair (caps : ValueCapabilities) (v : Values) (a b : AluGR) (swap : Bool) :
    let first := packedReadSpec a 2
    let second := packedReadSpec b (2 + first.1.length / 2)
    let orOp := if swap then PackedNaTOp.or (.temp 1) second.2 first.2
      else PackedNaTOp.or (.temp 1) first.2 second.2
    let ops := first.1 ++ second.1 ++ [orOp]
    ∃ next, execute v (emitPacked caps ops) = some next ∧
      read next (.natTemporary 1) = (if natBit v a || natBit v b then 1#64 else 0#64) ∧
      ∀ arg, (∀ n, arg ≠ .natTemporary n) → next arg = v arg := by
  dsimp only
  let k := 2 + (packedReadSpec a 2).1.length / 2
  let argA := bindNaTArg (packedReadSpec a 2).2
  let argB := bindNaTArg (packedReadSpec b k).2
  have distinct : a = 0 ∨ 2 ≠ k := by
    by_cases h : a = 0
    · exact .inl h
    · exact .inr (by simp [k, packedReadSpec, h])
  obtain ⟨stage, done, left, right, keep⟩ := readPackedPair caps v a b 2 k distinct
  change execute v (emitPacked caps ((packedReadSpec a 2).1 ++ (packedReadSpec b k).1)) =
    some stage at done
  change read stage argA = natWord v a at left
  change read stage argB = natWord v b at right
  let new := write (natWord v a ||| natWord v b) stage (.natTemporary 1)
  refine ⟨new, ?_, ?_, fun arg neq => (retain _ _ _ _ (neq 1)).trans
    (keep _ (neq 2) (neq k))⟩
  · rw [emitPackedAppend, sequence, done]
    cases swap
    · change some (write (read stage argA ||| read stage argB) stage (.natTemporary 1)) = some new
      rw [left, right]
    · change some (write (read stage argB ||| read stage argA) stage (.natTemporary 1)) = some new
      rw [left, right, BitVec.or_comm]
  · change new (.natTemporary 1) = _
    dsimp only [new]
    rw [getWritten, natWordOr]

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

def requiredNaT (kind : NaTInputs) (v : Values) (a b : AluGR) : Bool :=
  match kind with
  | .right => natBit v b
  | .both => natBit v a || natBit v b

private theorem fastNaTKnownSound (clear set : Nat → Word) (kind : NaTInputs)
    (v : Values) (a b : AluGR) (sound : soundFacts clear set v) :
    recordedFact (fastKnown kind (packedNaTFactSpec clear set a) (packedNaTFactSpec clear set b))
      (requiredNaT kind v a b) := by
  cases kind
  case right => exact sound b
  case both =>
    have sa := sound a
    have sb := sound b
    cases ha : packedNaTFactSpec clear set a <;>
      cases hb : packedNaTFactSpec clear set b <;>
      simp_all [recordedFact, fastKnown, requiredNaT]

private theorem stagedFastNaT (caps : ValueCapabilities) (kind : NaTInputs)
    (v : Values) (a b : AluGR) (readOrder : ReadEvaluation) (fact : PackedNaTFact)
    (consistent : recordedFact fact (requiredNaT kind v a b)) :
    let (ops, source) := newBitSpec kind fact a b readOrder
    ∃ next, execute v (emitPacked caps ops) = some next ∧
      read next (bindNaTArg source) = (if requiredNaT kind v a b then 1#64 else 0#64) ∧
      ∀ arg, (∀ n, arg ≠ .natTemporary n) → next arg = v arg := by
  cases fact
  case clear =>
    change requiredNaT kind v a b = false at consistent
    simp [newBitSpec, emitPacked, execute, bindNaTArg, read, consistent]
  case set =>
    change requiredNaT kind v a b = true at consistent
    simp [newBitSpec, emitPacked, execute, bindNaTArg, read, consistent]
  case unknown =>
    cases kind
    case right =>
      obtain ⟨next, done, value, keep⟩ := packedReadResult caps v b 1
      exact ⟨next, done, value, fun arg ne => keep arg (ne 1)⟩
    case both =>
      cases readOrder
      case leftFirst => exact fastReadPair caps v a b false
      case rightFirst =>
        simpa [newBitSpec, requiredNaT, Bool.or_comm] using fastReadPair caps v b a true

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

theorem fastNaTResult (caps : ValueCapabilities) (kind : NaTInputs) (dst a b : AluGR)
    (qp : IA64Tcg.Predicate) (v : Values) (clear set : Nat → Word) (order : ReadEvaluation)
    (live : dst ≠ 0) (isStatic : dst.val < 32) (sound : soundFacts clear set v) :
    ∃ next, execute v (emitPacked caps (fastPackedNatSpec kind dst a b qp clear set order)) =
      some next ∧ visible next =
        (fun r => v (.gr r), fun r => if r = dst ∧ v (.pr qp) ≠ 0#64
          then requiredNaT kind v a b else natBit v r) := by
  let fact := fastKnown kind (packedNaTFactSpec clear set a) (packedNaTFactSpec clear set b)
  have correct : recordedFact fact (requiredNaT kind v a b) :=
    fastNaTKnownSound clear set kind v a b sound
  unfold fastPackedNatSpec
  change ∃ next, execute v (emitPacked caps
    (if fact = packedNaTFactSpec clear set dst ∧ fact ≠ .unknown then []
    else let (ops, source) := newBitSpec kind fact a b order
         ops ++ [.deposit (.temp 0) (.word 0) source dst.val, .conditionalWrite qp (.temp 0)])) = _ ∧ _
  split
  · rename_i skipped
    have old : recordedFact fact (natBit v dst) := skipped.1.symm ▸ sound dst
    have already : natBit v dst = requiredNaT kind v a b := by
      obtain ⟨oldClear, oldSet⟩ := goodFact fact _ old
      obtain ⟨newClear, newSet⟩ := goodFact fact _ correct
      cases factMatch : fact
      · exact (oldClear factMatch).trans (newClear factMatch).symm
      · exact (oldSet factMatch).trans (newSet factMatch).symm
      · exact False.elim (skipped.2 factMatch)
    refine ⟨v, rfl, Prod.ext rfl ?_⟩
    funext r
    by_cases eq : r = dst
    · subst r
      simp [visible, already]
    · simp [visible, eq]
  · obtain ⟨stage, run, data, keep⟩ := stagedFastNaT caps kind v a b order fact correct
    let prep := newBitSpec kind fact a b order
    change execute v (emitPacked caps prep.1) = some stage at run
    change read stage (bindNaTArg prep.2) = (if requiredNaT kind v a b then 1#64 else 0#64) at data
    obtain ⟨next, finish, view⟩ :=
      commitPackedNaT caps dst qp stage prep.2 (requiredNaT kind v a b) data live isStatic
    refine ⟨next, ?_, ?_⟩
    · change execute v (emitPacked caps (prep.1 ++
        [.deposit (.temp 0) (.word 0) prep.2 dst.val, .conditionalWrite qp (.temp 0)])) = _
      rw [emitPackedAppend, sequence, run]
      exact finish
    · rw [view]
      have nats (r : AluGR) : natBit stage r = natBit v r := by
        simp only [natBit, bankArg, keep _ (by simp : ∀ n, ValueArgument.packedNaT _ ≠ .natTemporary n)]
      simp [nats, keep _ (by simp : ∀ n, ValueArgument.gr _ ≠ .natTemporary n),
        keep _ (by simp : ∀ n, ValueArgument.pr _ ≠ .natTemporary n)]

end IA64Alu.ValueEffects
