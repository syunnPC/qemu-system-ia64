/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

def populationCount (word : Word) : Word :=
  BitVec.ofNat 64 ((List.range 64).foldl (fun total bit =>
    total + (if word.getLsbD bit then 1 else 0)) 0)

def leadingZeroCount (word : Word) : Word :=
  BitVec.ofNat 64 (((List.range 64).reverse.takeWhile fun bit => !word.getLsbD bit).length)

theorem leadingZeroCount_zero : leadingZeroCount 0#64 = 64#64 := by decide

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects

open FullDecodeSpec (Word)

abbrev Values := ValueArgument → Word

def read (values : Values) : ValueArgument → Word
  | .constant v | .immediate v => v
  | arg => values arg

theorem readConst (values : Values) (v : Word) : read values (.constant v) = v := rfl
theorem readGr (values : Values) (r : IA64Tcg.Reg) : read values (.gr r) = values (.gr r) := rfl

def write (value : Word) (values : Values) (target : ValueArgument) : Values :=
  fun arg => if arg = target then value else values arg

def extract (source offset length : Word) : Word :=
  (source >>> offset) &&& ((1#64 <<< length) - 1#64)

def sextract (source offset length : Word) : Word :=
  (source <<< (64#64 - length - offset)).sshiftRight' (64#64 - length)

def operate (values : Values) (instruction : IrValueInsn) : Option Values :=
  let get := read values
  match instruction.opcode, instruction.arguments with
  | .mov, [out, value] => some (write (get value) values out)
  | .mul, [out, left, right] => some (write (get left * get right) values out)
  | .add, [out, left, right] => some (write (get left + get right) values out)
  | .sub, [out, left, right] => some (write (get left - get right) values out)
  | .and, [out, left, right] => some (write (get left &&& get right) values out)
  | .or, [out, left, right] => some (write (get left ||| get right) values out)
  | .xor, [out, left, right] => some (write (get left ^^^ get right) values out)
  | .not, [out, source] => some (write (~~~get source) values out)
  | .shl, [out, left, right] => some (write (get left <<< get right) values out)
  | .shr, [out, left, right] => some (write (get left >>> get right) values out)
  | .sar, [out, left, right] => some (write ((get left).sshiftRight' (get right)) values out)
  | .extract, [out, source, .immediate start, .immediate length] =>
    some (write (extract (get source) start length) values out)
  | .sextract, [out, source, .immediate start, .immediate length] =>
    some (write (sextract (get source) start length) values out)
  | .deposit, [out, base, source, .immediate start, .immediate length] =>
    let low := (1#64 <<< length) - 1#64
    let mask := low <<< start
    some (write ((get base &&& ~~~mask) ||| ((get source &&& low) <<< start)) values out)
  | .ctpop, [out, source] | .ctpopCall, [out, source] =>
    some (write (populationCount (get source)) values out)
  | .clz, [out, source, zero] | .clzCall, [out, source, zero] =>
    some (write (if get source = 0#64 then get zero else leadingZeroCount (get source)) values out)
  | .movcond .gtu, [out, a, b, yes, no] =>
    some (write (if get b < get a then get yes else get no) values out)
  | .movcond .ne, [out, a, b, yes, no] =>
    some (write (if get a ≠ get b then get yes else get no) values out)
  | .movcond .tstne, [out, a, mask, yes, no] =>
    some (write (if get a &&& get mask ≠ 0 then get yes else get no) values out)
  | _, _ => none

def execute (values : Values) : List IrValueInsn → Option Values
  | [] => some values
  | insn :: rest => (operate values insn).bind (fun updated => execute updated rest)

theorem sequence (values : Values) (front back : List IrValueInsn) :
    execute values (front ++ back) = (execute values front).bind fun after => execute after back := by
  induction front generalizing values with
  | nil => rfl
  | cons op rest ih =>
    simp only [List.cons_append, execute, Option.bind_assoc]
    congr 1
    funext next
    exact ih next

theorem getWritten (v : Word) (vs : Values) (a : ValueArgument) : write v vs a a = v := by
  simp [write]

theorem retain (v : Word) (vs : Values) (out other : ValueArgument) (diff : other ≠ out) :
    write v vs out other = vs other := by simp [write, diff]

theorem overwrite (first second : Word) (vs : Values) (a : ValueArgument) :
    write second (write first vs a) a = write second vs a := by
  funext q
  by_cases h : q = a <;> simp [write, h]

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects

open FullDecodeSpec (Word)

def emitPacked (caps : ValueCapabilities) (ops : List PackedNaTOp) : List IrValueInsn :=
  ops.flatMap (irValueSpec caps ∘ bindNaTOp)

def oneHot (position : Fin 64) : Word := (1 : Word) <<< position.val

def clearMask (position : Fin 64) : Word := ~~~oneHot position

private theorem clearMaskShape :
    ∀ (position : Fin 64), clearMask position ≠ 0 ∧ clearMask position ≠ -1 ∧
      ((clearMask position &&& (clearMask position + 1)) = 0) =
        (position = 63) ∧ (position = 63 → firstUnset (clearMask position) = 63) := by decide

private theorem clearMask63 : clearMask 63 = 0x7fffffffffffffff#64 := by decide

private theorem clearExtract (v : Word) :
    extract v 0 63 = v &&& clearMask 63 := by
  rw [clearMask63]
  dsimp only [extract]
  bv_decide

theorem executeAnd (caps : ValueCapabilities) (position : Fin 64) (out src : ValueArgument)
    (vs : Values) :
    execute vs (irValueSpec caps (.andi, [out, src, .immediate (clearMask position)])) =
      some (write (read vs src &&& clearMask position) vs out) := by
  obtain ⟨nonzero, notOnes, low, first⟩ := clearMaskShape position
  simp only [irValueSpec, andImmediate, if_neg nonzero, if_neg notOnes]
  split
  · rename_i cap
    have last := low.mp cap.1
    subst position
    simp only [one, execute, operate, Option.bind_some, first rfl]
    exact congrArg (fun a => some (write a vs out)) (clearExtract (read vs src))
  · rfl

private theorem oneHotShape : ∀ (pos : Fin 64), oneHot pos ≠ 0 ∧ oneHot pos ≠ -1 := by decide

theorem executeOr (caps : ValueCapabilities) (position : Fin 64) (out src : ValueArgument)
    (vs : Values) :
    execute vs (irValueSpec caps (.ori, [out, src, .immediate (oneHot position)])) =
      some (write (read vs src ||| oneHot position) vs out) := by
  obtain ⟨nonzero, notOnes⟩ := oneHotShape position
  simp only [irValueSpec, if_neg notOnes, zeroFold, if_neg nonzero]
  rfl

def bankArg (r : AluGR) : ValueArgument := .packedNaT (r.val / 64)
def bitIndex (r : AluGR) : Fin 64 := ⟨r.val % 64, Nat.mod_lt _ (by decide)⟩

def natBit (vs : Values) (r : AluGR) : Bool :=
  if r = 0 then false else (vs (bankArg r)).getLsbD (bitIndex r).val

def recordedFact (fact : PackedNaTFact) (state : Bool) : Prop :=
  match fact with
  | .clear => state = false
  | .set => state = true
  | .unknown => True

def soundFacts (clear set : Nat → Word) (vs : Values) : Prop :=
  ∀ r : AluGR, recordedFact (packedNaTFactSpec clear set r) (natBit vs r)

theorem natStorageNotGR (r : AluGR) (v : Word) (vs : Values) (destination : AluGR) :
    natBit (write v vs (.gr destination)) r = natBit vs r := by
  simp [natBit, bankArg, write]

def backedNat (vs : Values) (r : AluGR) (data : Bool) : Values :=
  let loc := bankArg r
  let bit := bitIndex r
  let prior := vs loc
  write (if data then prior ||| oneHot bit else prior &&& clearMask bit) vs loc

private theorem oneHotAt (pos target : Fin 64) :
    (oneHot pos).getLsbD target.val = decide (target = pos) := by
  unfold oneHot
  rw [BitVec.getLsbD_shiftLeft]
  have h64 : target.val < 64 := target.isLt
  have lit (i : Nat) : (1 : Word).getLsbD i = decide (i = 0) := by
    change (1#64).getLsbD i = _
    simp
  rw [lit]
  by_cases eq : target = pos
  · subst pos
    simp [h64]
  · by_cases below : target.val < pos.val
    · simp [below, eq]
    · have nonzero : target.val - pos.val ≠ 0 := by
        have ne : target.val ≠ pos.val := fun h => eq (Fin.ext h)
        omega
      simp [h64, below, nonzero, eq]

private theorem maskedWord (x : Word) (pos : Fin 64) :
    x &&& oneHot pos = if x.getLsbD pos.val then oneHot pos else 0#64 := by
  apply BitVec.eq_of_getLsbD_eq
  intro i bound
  let j : Fin 64 := ⟨i, bound⟩
  change (x &&& oneHot pos).getLsbD j.val = (if x.getLsbD pos.val then oneHot pos else 0#64).getLsbD j.val
  rw [BitVec.getLsbD_and, oneHotAt]
  by_cases eq : j = pos
  · rw [eq]
    by_cases value : x.getLsbD pos.val = true
    · rw [if_pos value, value, oneHotAt]
      rfl
    · have no : x.getLsbD pos.val = false := Bool.eq_false_iff.mpr value
      rw [if_neg value, no]
      simp
  · rw [decide_eq_false eq]
    by_cases value : x.getLsbD pos.val = true
    · rw [if_pos value, oneHotAt, decide_eq_false eq]
      cases x.getLsbD j.val <;> simp
    · rw [if_neg value]
      cases x.getLsbD j.val <;> simp

private theorem packedReadMask (x : Word) (position : Fin 64) :
    (x &&& oneHot position ≠ 0) ↔ x.getLsbD position.val = true := by
  rw [maskedWord]
  cases q : x.getLsbD position.val
  · simp
  · simpa only [if_true] using (iff_true_intro (oneHotShape position).1)


theorem oneBitWrite (x : Word) (position target : Fin 64) (b : Bool) :
    (if b then x ||| oneHot position else x &&& clearMask position).getLsbD target.val =
      if target = position then b else x.getLsbD target.val := by
  cases b <;> simp only [clearMask, if_true, Bool.false_eq_true, if_false,
    BitVec.getLsbD_and, BitVec.getLsbD_not, BitVec.getLsbD_or, oneHotAt]
  all_goals
    by_cases eq : target = position <;> simp [eq, target.isLt]

theorem allNatBits (values : Values) (dst : AluGR) (b : Bool) (dstNonzero : dst ≠ 0)
    (q : AluGR) :
    natBit (backedNat values dst b) q = if q = dst then b else natBit values q := by
  by_cases archZero : q = 0
  · simp [natBit, archZero, Ne.symm dstNonzero]
  · simp only [natBit, archZero, if_false, backedNat, write]
    by_cases sameBank : bankArg q = bankArg dst
    · rw [if_pos sameBank, oneBitWrite]
      have bankEq : q.val / 64 = dst.val / 64 := by
        exact ValueArgument.packedNaT.inj sameBank
      by_cases sameBit : bitIndex q = bitIndex dst
      · rw [if_pos sameBit]
        have rem : q.val % 64 = dst.val % 64 := congrArg Fin.val sameBit
        have same : q = dst := by
          apply Fin.ext
          have a := Nat.mod_add_div q.val 64
          have b := Nat.mod_add_div dst.val 64
          omega
        simp [same]
      · rw [if_neg sameBit, if_neg (fun h => sameBit (congrArg bitIndex h))]
        rw [sameBank]
    · rw [if_neg sameBank, if_neg (fun h => sameBank (congrArg bankArg h))]

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects

open FullDecodeSpec (Word)

abbrev Visible := (IA64Tcg.Reg → Word) × (IA64Tcg.Reg → Bool)

def visible (v : Values) : Visible := (fun r => v (.gr r), natBit v)

def sdCopy (v : Values) (dst src : AluGR) : Visible :=
  (fun r => v (.gr r), fun r => if r = dst then natBit v src else natBit v r)

private theorem dirtyPreserves (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst : AluGR) (values : Values) :
    ∃ next, execute values (emitPacked caps (dirtySpec dirty dst)) = some next ∧
      ∀ arg, (∀ n, arg ≠ .stackedDirty n) → next arg = values arg := by
  unfold dirtySpec dirtyOpsSpec
  split
  · dsimp only
    split
    · exact ⟨values, rfl, fun _ _ => rfl⟩
    · let idx := dst.val - 32
      let pos : Fin 64 := ⟨idx % 64, Nat.mod_lt _ (by decide)⟩
      let row := ValueArgument.stackedDirty (idx / 64)
      let value := read values row ||| oneHot pos
      refine ⟨write value values row, ?_, fun _ h => retain _ _ _ _ (h _)⟩
      simp only [emitPacked, List.map_cons, List.map_nil, List.flatMap_cons,
        List.flatMap_nil, List.append_nil, Function.comp_apply, bindNaTOp]
      exact executeOr caps pos row row values
  · exact ⟨values, rfl, fun _ _ => rfl⟩

private theorem natKept {v next : Values}
    (keep : ∀ arg, (∀ n, arg ≠ .stackedDirty n) → next arg = v arg) (r : AluGR) :
    natBit next r = natBit v r := by
  simp only [natBit, bankArg, keep _ (by simp : ∀ n, ValueArgument.packedNaT _ ≠ .stackedDirty n)]

private theorem dirtyPrefix (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst : AluGR) (values : Values) :
    ∃ next, execute values (emitPacked caps (dirtySpec dirty dst)) = some next ∧
      (∀ r, next (.gr r) = values (.gr r)) ∧
      (∀ r, natBit next r = natBit values r) ∧
      (∀ index, next (.packedNaT index) = values (.packedNaT index)) := by
  obtain ⟨next, done, keep⟩ := dirtyPreserves caps dirty dst values
  exact ⟨next, done, fun _ => keep _ (by simp), natKept keep, fun _ => keep _ (by simp)⟩

private theorem goodFact (known : PackedNaTFact) (old : Bool)
    (fact : recordedFact known old) :
    (known = .clear → old = false) ∧ (known = .set → old = true) := by
  cases known <;> simp_all [recordedFact]

private theorem writeNatView (v : Values) (dst : AluGR) (bit : Bool) (live : dst ≠ 0) :
    visible (backedNat v dst bit) =
      (fun r => v (.gr r), fun r => if r = dst then bit else natBit v r) := by
  apply Prod.ext
  · funext r
    rfl
  · funext r
    exact allNatBits v dst bit live r

private theorem unchangedNatView (v : Values) (dst : AluGR) (bit : Bool)
    (old : natBit v dst = bit) :
    visible v = (fun r => v (.gr r), fun r => if r = dst then bit else natBit v r) := by
  apply Prod.ext
  · rfl
  · funext r
    by_cases check : r = dst
    · subst r
      simp [visible, old]
    · simp [visible, check]

private theorem emitPackedAppend (caps : ValueCapabilities) (a b : List PackedNaTOp) :
    emitPacked caps (a ++ b) = emitPacked caps a ++ emitPacked caps b := by
  simp [emitPacked]

private theorem executePackedKnown (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst : AluGR) (values : Values) (known : PackedNaTFact) (bit : Bool)
    (live : dst ≠ 0) (sound : recordedFact known (natBit values dst)) :
    ∃ next, execute values (emitPacked caps (packedClearSetSpec bit known dst dirty)) = some next ∧
      visible next = (fun r => values (.gr r), fun r => if r = dst then bit else natBit values r) := by
  obtain ⟨start, dirtyDone, grs, nats, packed⟩ := dirtyPrefix caps dirty dst values
  have expect : (fun r => start (.gr r), fun r => if r = dst then bit else natBit start r) =
      (fun r => values (.gr r), fun r => if r = dst then bit else natBit values r) := by
    simp [grs, nats]
  have exact := goodFact known (natBit values dst) sound
  simp only [packedClearSetSpec, if_neg live, emitPackedAppend, sequence, dirtyDone, Option.bind]
  cases bit
  · by_cases already : known = .clear
    · refine ⟨start, ?_, ?_⟩
      · simp [already, emitPacked, execute]
      · rw [← expect]
        exact unchangedNatView _ _ _ ((nats dst).trans (exact.1 already))
    · refine ⟨backedNat start dst false, ?_, (writeNatView start dst false live).trans expect⟩
      simp only [Bool.false_eq_true, if_false, already, emitPacked, List.flatMap_cons, List.flatMap_nil,
        List.append_nil, Function.comp_apply, bindNaTOp]
      exact executeAnd caps (bitIndex dst) (bankArg dst) (bankArg dst) start
  · by_cases already : known = .set
    · refine ⟨start, ?_, ?_⟩
      · simp [already, emitPacked, execute]
      · rw [← expect]
        exact unchangedNatView _ _ _ ((nats dst).trans (exact.2 already))
    · refine ⟨backedNat start dst true, ?_, (writeNatView start dst true live).trans expect⟩
      simp only [if_true, already, if_false, emitPacked, List.flatMap_cons, List.flatMap_nil,
        List.append_nil, Function.comp_apply, bindNaTOp]
      exact executeOr caps (bitIndex dst) (bankArg dst) (bankArg dst) start

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects

open FullDecodeSpec (Word)

private theorem readPacked (v : Values) (r : AluGR) : read v (bankArg r) = v (bankArg r) := rfl


private theorem clearAlready (v : Values) (r : AluGR) (live : r ≠ 0)
    (low : natBit v r = false) : v (bankArg r) &&& clearMask (bitIndex r) = v (bankArg r) := by
  have algebra (x mask : Word) : x &&& ~~~mask = x ^^^ (x &&& mask) := by bv_decide
  have no := low
  simp only [natBit, if_neg live] at no
  unfold clearMask
  rw [algebra, maskedWord, no]
  simp

private theorem setAlready (v : Values) (r : AluGR) (live : r ≠ 0)
    (high : natBit v r = true) : v (bankArg r) ||| oneHot (bitIndex r) = v (bankArg r) := by
  have algebra (x mask : Word) (h : x &&& mask = mask) : x ||| mask = x := by bv_decide
  apply algebra
  have yes := high
  simp only [natBit, if_neg live] at yes
  rw [maskedWord, if_pos yes]

private theorem readRetainOn {a b : Values} {q : ValueArgument}
    (all : ∀ arg, (∀ n, arg ≠ .stackedDirty n) → a arg = b arg)
    (h : ∀ n, q ≠ .stackedDirty n) : read a q = read b q := by
  cases q <;> simp only [read] <;> exact all _ h

private theorem readAfterOtherWrite (w : Word) (v : Values) (dst arg : ValueArgument)
    (diff : arg ≠ dst) :
    read (write w v dst) arg = read v arg := by
  cases arg <;> simp [read, write, diff]

private theorem executeMaskedTest (caps : ValueCapabilities) (dirty : DirtyFacts) (dst : AluGR)
    (values : Values) (known : PackedNaTFact) (test : PackedNaTArg) (mask : Word)
    (fresh : Nat) (data : Bool) (live : dst ≠ 0)
    (sound : recordedFact known (natBit values dst))
    (freshTest : ∀ n, fresh ≤ n → bindNaTArg test ≠ .natTemporary n)
    (testValue : (read values (bindNaTArg test) &&& mask ≠ 0) ↔ data = true) :
    ∃ next, execute values (emitPacked caps (packedMaskedSpec known dst dirty test mask fresh)) =
      some next ∧ visible next =
        (fun r => values (.gr r), fun r => if r = dst then data else natBit values r) := by
  obtain ⟨start, done, keep⟩ := dirtyPreserves caps dirty dst values
  let low := start (bankArg dst) &&& clearMask (bitIndex dst)
  let high := start (bankArg dst) ||| oneHot (bitIndex dst)
  have validFact := goodFact known (natBit values dst) sound
  have expect : (fun r => start (.gr r), fun r => if r = dst then data else natBit start r) =
      (fun r => values (.gr r), fun r => if r = dst then data else natBit values r) := by
    have patch (r : AluGR) : natBit start r = natBit values r := by
      simp only [natBit, bankArg]
      rw [keep _ (by simp)]
    exact Prod.ext (funext fun _ => keep _ (by simp)) (funext fun r => by simp [patch])
  have testNotDirty : ∀ n, bindNaTArg test ≠ .stackedDirty n := by
    cases test <;> simp [bindNaTArg]
  have eqIf (work : Values) (a b : ValueArgument)
      (lo : read work a = low) (hi : read work b = high)
      (testRead : read work (bindNaTArg test) = read values (bindNaTArg test))
      (pack : work (bankArg dst) = start (bankArg dst)) :
      execute work [⟨.movcond .tstne, [bankArg dst, bindNaTArg test,
        .constant mask, b, a]⟩] = some (backedNat work dst data) := by
    simp only [execute, operate, Option.bind, readConst, lo, hi, testRead,
      testValue, backedNat, low, high, readPacked, pack]
  have sameNat (work : Values) (g : ∀ r, work (.gr r) = start (.gr r))
      (p : ∀ row, work (.packedNaT row) = start (.packedNaT row)) :
      visible (backedNat work dst data) =
        (fun r => values (.gr r), fun r => if r = dst then data else natBit values r) := by
    rw [writeNatView _ _ _ live, ← expect]
    have patch (r : AluGR) : natBit work r = natBit start r := by
      simp only [natBit, bankArg, p]
    exact Prod.ext (funext g) (funext fun r => by simp [patch])
  have testStart : read start (bindNaTArg test) = read values (bindNaTArg test) :=
    readRetainOn keep testNotDirty
  have testFresh : bindNaTArg test ≠ .natTemporary fresh := freshTest _ (by omega)
  have testNext : bindNaTArg test ≠ .natTemporary (fresh + 1) := freshTest _ (by omega)
  simp only [packedMaskedSpec, if_neg live, List.append_assoc]
  rw [emitPackedAppend, sequence, done]
  simp only [Option.bind]
  cases known
  case clear =>
    let staged := write high start (.natTemporary fresh)
    refine ⟨backedNat staged dst (data), ?_, ?_⟩
    · have lowIs : read staged (bankArg dst) = low := by
        simp only [staged, readPacked, bankArg, write]
        exact (clearAlready start dst live ((natKept keep dst).trans (validFact.1 rfl))).symm
      have highIs : read staged (.natTemporary fresh) = high := by simp [staged, read, write]
      have testStaged : read staged (bindNaTArg test) = read values (bindNaTArg test) := by
        simp [staged, readAfterOtherWrite, testFresh, testNext, testStart]
      have selector := eqIf staged (bankArg dst) (.natTemporary fresh) lowIs highIs testStaged rfl
      simp only [reduceCtorEq, if_true, if_false, List.nil_append, emitPacked, List.flatMap_append,
        List.flatMap_cons, List.flatMap_nil, List.append_nil, Function.comp_apply, bindNaTOp,
        bindNaTArg, bank]
      rw [sequence]
      change (execute start (irValueSpec caps (.ori, [.natTemporary fresh, bankArg dst,
          .immediate (oneHot (bitIndex dst))]))).bind _ = _
      rw [executeOr, Option.bind]
      exact selector
    · exact sameNat staged (fun _ => rfl) (fun _ => rfl)
  case set =>
    let staged := write low start (.natTemporary fresh)
    refine ⟨backedNat staged dst (data), ?_, ?_⟩
    · have lowIs : read staged (.natTemporary fresh) = low := by simp [staged, read, write]
      have highIs : read staged (bankArg dst) = high := by
        simp only [staged, readPacked, bankArg, write]
        exact (setAlready start dst live ((natKept keep dst).trans (validFact.2 rfl))).symm
      have testStaged : read staged (bindNaTArg test) = read values (bindNaTArg test) := by
        simp [staged, readAfterOtherWrite, testFresh, testNext, testStart]
      have selector := eqIf staged (.natTemporary fresh) (bankArg dst) lowIs highIs testStaged rfl
      simp only [reduceCtorEq, if_true, if_false, List.nil_append, List.append_nil, emitPacked, List.flatMap_append,
        List.flatMap_cons, List.flatMap_nil, Function.comp_apply, bindNaTOp, bindNaTArg, bank]
      rw [sequence]
      change (execute start (irValueSpec caps (.andi, [.natTemporary fresh, bankArg dst,
          .immediate (clearMask (bitIndex dst))]))).bind _ = _
      rw [executeAnd, Option.bind]
      exact selector
    · exact sameNat staged (fun _ => rfl) (fun _ => rfl)
  case unknown =>
    let lower := write low start (.natTemporary fresh)
    let staged := write high lower (.natTemporary (fresh + 1))
    refine ⟨backedNat staged dst (data), ?_, ?_⟩
    · have lowIs : read staged (.natTemporary fresh) = low := by simp [staged, lower, read, write]
      have highIs : read staged (.natTemporary (fresh + 1)) = high := by simp [staged, read, write]
      have testStaged : read staged (bindNaTArg test) = read values (bindNaTArg test) := by
        simp [staged, lower, readAfterOtherWrite, testFresh, testNext, testStart]
      have selector := eqIf staged (.natTemporary fresh) (.natTemporary (fresh + 1)) lowIs highIs testStaged rfl
      simp only [reduceCtorEq, if_false, List.nil_append, List.cons_append, emitPacked, List.flatMap_append,
        List.flatMap_cons, List.flatMap_nil, List.append_nil, Function.comp_apply,
        bindNaTOp, bindNaTArg, bank]
      rw [sequence]
      change (execute start (irValueSpec caps (.andi, [.natTemporary fresh, bankArg dst,
          .immediate (clearMask (bitIndex dst))]))).bind _ = _
      rw [executeAnd, Option.bind, sequence]
      change (execute lower (irValueSpec caps (.ori, [.natTemporary (fresh + 1), bankArg dst,
          .immediate (oneHot (bitIndex dst))]))).bind _ = _
      rw [executeOr, Option.bind]
      exact selector
    · exact sameNat staged (fun _ => rfl) (fun _ => rfl)

private theorem executePackedUnknown (caps : ValueCapabilities) (dirty : DirtyFacts)
    (dst src : AluGR) (values : Values) (known : PackedNaTFact)
    (live : dst ≠ 0) (sourceLive : src ≠ 0)
    (sound : recordedFact known (natBit values dst)) :
    ∃ next, execute values
      (emitPacked caps (packedMaskedSpec known dst dirty (bank src) (bit src) 0)) = some next ∧
      visible next = sdCopy values dst src := by
  apply executeMaskedTest caps dirty dst values known (bank src) (bit src) 0
    (natBit values src) live sound (by intro n _; simp [bank, bindNaTArg])
  simpa only [natBit, if_neg sourceLive] using
    packedReadMask (values (bankArg src)) (bitIndex src)

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects

theorem unaryNaTCopy (caps : ValueCapabilities) (dirty : DirtyFacts) (dst src aux : AluGR)
    (values : Values) (clear set : Nat → FullDecodeSpec.Word) (live : dst ≠ 0)
    (sound : soundFacts clear set values) :
    ∃ result, execute values (emitPacked caps
        (ordinaryPackedNaTSpec (.unary .optimized .right) dst aux src clear set dirty)) = some result ∧
      visible result = sdCopy values dst src := by
  simp only [ordinaryPackedNaTSpec, packedUnary, if_neg live]
  by_cases alias : dst = src
  · rw [if_pos alias]
    obtain ⟨next, run, grs, nats, _⟩ := dirtyPrefix caps dirty dst values
    refine ⟨next, run, ?_⟩
    apply Prod.ext
    · funext r
      exact grs r
    · funext r
      rw [show (visible next).2 r = natBit next r from rfl, nats]
      by_cases h : r = src <;> simp [sdCopy, alias, h]
  · rw [if_neg alias]
    have good := sound src
    have destination := sound dst
    cases known : packedNaTFactSpec clear set src with
    | clear =>
      have low := (goodFact _ _ good).1 known
      simpa only [sdCopy, low] using
        executePackedKnown caps dirty dst values (packedNaTFactSpec clear set dst) false live destination
    | set =>
      have high := (goodFact _ _ good).2 known
      simpa only [sdCopy, high] using
        executePackedKnown caps dirty dst values (packedNaTFactSpec clear set dst) true live destination
    | unknown =>
      have nonzero : src ≠ 0 := by
        intro zero
        simp [packedNaTFactSpec, zero] at known
      exact executePackedUnknown caps dirty dst src values (packedNaTFactSpec clear set dst) live nonzero destination

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects

open FullDecodeSpec (Word)

inductive Admission where
  | enter
  | skip
  | illegal (ip raw : Word) (slot : BitVec 32)
  deriving DecidableEq

def frameResult (sof : BitVec 8) : List FrameOp → Admission
  | [] => .enter
  | .branchSof .gtu bound :: rest =>
    if sof.zeroExtend 32 > bound then .enter else frameResult sof rest
  | .raiseException 2 ip raw slot :: _ => .illegal ip raw slot
  | _ :: rest => frameResult sof rest

def writable (dst : IA64Tcg.Reg) (sof : BitVec 8) : Prop :=
  dst ≠ 0 ∧ (dst.val < 32 ∨ dst.val < 32 + sof.toNat)

instance (dst : IA64Tcg.Reg) (sof : BitVec 8) : Decidable (writable dst sof) := by
  unfold writable
  infer_instance

theorem frameResultMatches (dst : IA64Tcg.Reg) (sof : BitVec 8) (checked : Nat)
    (cached : Bool) (ip raw : Word) (slot : BitVec 32) (sound : checked ≤ sof.toNat) :
    frameResult sof (frameOpsSpec dst checked cached ip raw slot) =
      if writable dst sof then .enter else .illegal ip raw slot := by
  by_cases zero : dst = 0
  · simp [frameOpsSpec, zero, frameResult, writable]
  · by_cases early : dst.val < 32 ∨ dst.val < 32 + checked
    · have allowed : writable dst sof := by
        unfold writable
        refine ⟨zero, ?_⟩
        omega
      simp only [frameOpsSpec, zero, if_false, early, if_true, frameResult, allowed]
    · have notStatic : ¬dst.val < 32 := fun h => early (.inl h)
      have bound : (BitVec.ofNat 32 (dst.val - 32)).toNat = dst.val - 32 := by
        simp only [BitVec.toNat_ofNat]
        exact Nat.mod_eq_of_lt (by have := dst.isLt; omega)
      have comparison : (sof.zeroExtend 32 > BitVec.ofNat 32 (dst.val - 32)) ↔ writable dst sof := by
        rw [show writable dst sof ↔ dst.val < 32 + sof.toNat from
          ⟨fun h => h.2.resolve_left notStatic, fun h => ⟨zero, .inr h⟩⟩]
        change (BitVec.ofNat 32 (dst.val - 32)).toNat < (sof.zeroExtend 32).toNat ↔
          dst.val < 32 + sof.toNat
        rw [bound]
        have upper : (sof.zeroExtend 32).toNat = sof.toNat := by
          simp [BitVec.zeroExtend, Nat.mod_eq_of_lt (show sof.toNat < 2^32 by have := sof.isLt; omega)]
        rw [upper]
        omega
      cases cached <;>
        simp only [frameOpsSpec, zero, early, Bool.false_eq_true, if_false, if_true,
          List.nil_append, List.cons_append, frameResult, comparison]
      all_goals split <;> rfl

def taken (actual : Bool) : PredicateGate → Bool
  | .nullified => false
  | .direct => true
  | .skipWhen .. => actual

def predicateSound (q : IA64Tcg.Predicate) (fact : Option Bool) (actual : Bool) : Prop :=
  (q = 0 → actual = true) ∧ ∀ known, fact = some known → actual = known

theorem predicateMatches (q : IA64Tcg.Predicate) (fact : Option Bool) (actual : Bool)
    (sound : predicateSound q fact actual) :
    taken actual (predicateGateSpec q fact) = actual := by
  cases fact with
  | none =>
    by_cases zero : q = 0
    · simp [predicateGateSpec, zero, taken, sound.1 zero]
    · simp [predicateGateSpec, zero, taken]
  | some known =>
    have eq := sound.2 known rfl
    cases known <;> simp [predicateGateSpec, taken, eq]

def architecturalAdmission (executed : Bool) (dst : IA64Tcg.Reg) (sof : BitVec 8)
    (ip raw : Word) (slot : BitVec 32) : Admission :=
  if !executed then .skip
  else if writable dst sof then .enter else .illegal ip raw slot

theorem entryMatches (q : IA64Tcg.Predicate) (fact : Option Bool) (pr : Bool)
    (dst : IA64Tcg.Reg) (sof : BitVec 8) (checked : Nat) (cached : Bool)
    (ip raw : Word) (slot : BitVec 32)
    (sound : predicateSound q fact pr) (cacheSound : checked ≤ sof.toNat) :
    (if taken pr (predicateGateSpec q fact) then
      frameResult sof (frameOpsSpec dst checked cached ip raw slot)
    else .skip) = architecturalAdmission pr dst sof ip raw slot := by
  rw [predicateMatches q fact pr sound, frameResultMatches _ _ _ _ _ _ _ cacheSound]
  cases pr <;> rfl

end IA64Alu.ValueEffects
