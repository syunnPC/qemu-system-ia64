/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Compare

open IA64Alu (ValueArgument IrValueInsn ValueCapabilities PackedNaTFact)

abbrev Predicate := IA64Tcg.Predicate
abbrev Word := BitVec 64

inductive Label where
  | noNat | done | qualifier | testDone
  deriving DecidableEq

inductive Operation where
  | value (op : IrValueInsn)
  | test (relation : Relation) (output left right : ValueArgument)
  | branch (nonzero : Bool) (source : ValueArgument) (target : Label)
  | jump (target : Label)
  | label (target : Label)
  deriving DecidableEq

private def guarded (dst : Predicate) (steps : List Operation) : List Operation :=
  if dst = 0 then [] else steps

private def move (dst src : ValueArgument) : Operation :=
  .value ⟨.mov, [dst, src]⟩

private def bitwise (op : IA64Alu.IrValueOpcode) (dst src2 src3 : ValueArgument) : Operation :=
  .value ⟨op, [dst, src2, src3]⟩

private def targetMov (dst : Predicate) (src : ValueArgument) : List Operation :=
  guarded dst [move (.pr dst) src]

private def targetBin (op : IA64Alu.IrValueOpcode) (dst : Predicate) (src : ValueArgument) :
    List Operation :=
  guarded dst [bitwise op (.pr dst) (.pr dst) src]

def expectedWrite (mode : Update) (p q : Predicate) (result inverted : ValueArgument) :
    List Operation :=
  match mode with
  | .complement => targetMov p result ++ guarded q [bitwise .xor (.pr q) result (.constant 1)]
  | .andBoth => targetBin .and p result ++ targetBin .and q result
  | .orBoth => targetBin .or p result ++ targetBin .or q result
  | .orAndComplement =>
    targetBin .or p result ++ guarded q [
      bitwise .xor inverted result (.constant 1), bitwise .and (.pr q) (.pr q) inverted]

-- The fixed C switch writes p1 before p2, including when the latter
-- requests a temporary to invert the condition.
def cCompareWrite (mode : Update) (p q : Predicate) (result inverted : ValueArgument) :
    List Operation :=
  let pReg := ValueArgument.pr p
  let qReg := ValueArgument.pr q
  let selected := if mode = .andBoth then
    ([bitwise .and pReg pReg result], [bitwise .and qReg qReg result])
  else if mode = .orBoth then
    ([bitwise .or pReg pReg result], [bitwise .or qReg qReg result])
  else if mode = .orAndComplement then
    ([bitwise .or pReg pReg result],
      [bitwise .xor inverted result (.constant 1), bitwise .and qReg qReg inverted])
  else
    ([move pReg result], [bitwise .xor qReg result (.constant 1)])
  (if p ≠ 0 then selected.1 else []) ++ (if q ≠ 0 then selected.2 else [])

theorem compareWrite_matches (mode : Update) (p q : Predicate) (result inverted : ValueArgument) :
    cCompareWrite mode p q result inverted = expectedWrite mode p q result inverted := by
  cases mode <;> by_cases a : p = 0 <;> by_cases b : q = 0 <;>
    simp [cCompareWrite, expectedWrite, targetMov, targetBin, guarded, a, b]

private def clears (p q : Predicate) : List Operation :=
  targetMov p (.constant 0) ++ targetMov q (.constant 0)

private def leavesOnNaT : Update → Bool
  | .orBoth | .orAndComplement => true
  | _ => false

private def readsFor (first second : PackedNaTFact) : Bool × Bool :=
  (first = .unknown, second = .unknown)

inductive NaTRoute where
  | normal
  | knownNaT (writes : List Operation)
  | check (readFirst readSecond : Bool) (guard : ValueArgument → List Operation)

def expectedNaT (mode : Update) (p q : Predicate) (a b : PackedNaTFact) : NaTRoute :=
  match a, b with
  | .set, _ | _, .set =>
    .knownNaT (if leavesOnNaT mode then [] else clears p q)
  | .clear, .clear => .normal
  | _, _ =>
    let (first, second) := readsFor a b
    .check first second fun value =>
      if leavesOnNaT mode then [.branch true value .done]
      else [.branch false value .noNat] ++ clears p q ++ [.jump .done, .label .noNat]

def cNaTRoute (mode : Update) (p q : Predicate) (a b : PackedNaTFact) : NaTRoute :=
  let preserve := mode == .orBoth || mode == .orAndComplement
  if a == .set || b == .set then
    .knownNaT (if preserve then [] else clears p q)
  else if a == .clear && b == .clear then .normal
  else .check (a != .clear) (b != .clear) fun src =>
    if preserve then [.branch true src .done]
    else [.branch false src .noNat] ++ clears p q ++ [.jump .done, .label .noNat]

theorem compareNaT_matches (mode : Update) (p q : Predicate) (a b : PackedNaTFact) :
    cNaTRoute mode p q a b = expectedNaT mode p q a b := by
  cases mode <;> cases a <;> cases b <;> rfl

open IA64Alu

structure Operands where
  first : IA64Tcg.Reg
  second : IA64Tcg.Reg
  immediate : Word
  firstPredicate : Predicate
  secondPredicate : Predicate

structure Context where
  caps : ValueCapabilities
  supportSignedExtract : Nat → Bool
  knownClear : Nat → Word
  knownSet : Nat → Word

private def compareRead (native : Bool) (ctx : Context) (r : IA64Tcg.Reg) (index : Nat) :
    List Operation × ValueArgument :=
  let (steps, result) := if native then cPackedRead r index else packedReadSpec r index
  let ops := if native then cIrValue ctx.caps else irValueSpec ctx.caps
  ((steps.flatMap (ops ∘ bindNaTOp)).map .value, bindNaTArg result)

private def natReads (native : Bool) (ctx : Context) (i : Operands) (first second : Bool) :
    List Operation × ValueArgument :=
  match second, first with
  | false, false => ([], .constant 0)
  | false, true => compareRead native ctx i.first 0
  | true, false => compareRead native ctx i.second 0
  | true, true =>
    let (right, rb) := compareRead native ctx i.second 0
    let (left, lb) := compareRead native ctx i.first 1
    (right ++ left ++ [bitwise .or rb rb lb], rb)

private def compareCompute (native : Bool) (ctx : Context) (cfg : Recipe) (i : Operands) :
    List Operation :=
  let left := if cfg.immediate then ValueArgument.constant i.immediate else grInput i.first
  let right := grInput i.second
  let result := ValueArgument.temporary 2
  let inverted := ValueArgument.temporary 3
  let (before, a, b) : List Operation × ValueArgument × ValueArgument := match cfg.width with
    | .full64 => ([], left, right)
    | width =>
      let out1 := ValueArgument.temporary 0
      let out2 := ValueArgument.temporary 1
      let extend := if native then cExtensionOps else extendValueSpec
      let recipe : Extension := ⟨width = InputWidth.signed32, 32⟩
      let widen := extend ctx.caps ctx.supportSignedExtract recipe
      ((widen out1 left ++ widen out2 right).map Operation.value, out1, out2)
  let write := if native then cCompareWrite else expectedWrite
  before ++ [.test cfg.relation result a b] ++ write cfg.update i.firstPredicate i.secondPredicate result inverted

private def resolve (native : Bool) (ctx : Context) (cfg : Recipe) (i : Operands)
    (route : NaTRoute) : List Operation :=
  match route with
  | .normal => compareCompute native ctx cfg i
  | .knownNaT writes => writes
  | .check first second guard =>
    let (reads, result) := natReads native ctx i first second
    reads ++ guard result ++ compareCompute native ctx cfg i ++ [.label .done]

def cCompareBody (ctx : Context) (op : Opcode) (i : Operands) : List Operation :=
  let cfg := cRecipe op
  let fact := cPackedNaTFact ctx.knownClear ctx.knownSet
  let first := if cfg.immediate then .clear else fact i.first
  resolve true ctx cfg i (cNaTRoute cfg.update i.firstPredicate i.secondPredicate first (fact i.second))

def expectedCompareBody (ctx : Context) (op : Opcode) (i : Operands) : List Operation :=
  let cfg := expectedRecipe op
  let fact := packedNaTFactSpec ctx.knownClear ctx.knownSet
  let first := if cfg.immediate then .clear else fact i.first
  resolve false ctx cfg i (expectedNaT cfg.update i.firstPredicate i.secondPredicate first (fact i.second))

private theorem compareRead_matches (ctx : Context) (reg : IA64Tcg.Reg) (idx : Nat) :
    compareRead true ctx reg idx = compareRead false ctx reg idx := by
  have wrappers : cIrValue ctx.caps = irValueSpec ctx.caps := funext (irValue_match ctx.caps)
  simp only [compareRead, if_true, Bool.false_eq_true, if_false, packedRead, wrappers]

private theorem natReads_matches (ctx : Context) (i : Operands) (a b : Bool) :
    natReads true ctx i a b = natReads false ctx i a b := by
  cases a <;> cases b <;> simp only [natReads, compareRead_matches]

private theorem compareCompute_matches (ctx : Context) (cfg : Recipe) (i : Operands) :
    compareCompute true ctx cfg i = compareCompute false ctx cfg i := by
  cases cfg with
  | mk relation width immediate update =>
    cases width <;> simp only [compareCompute, if_true, if_false, Bool.false_eq_true, compareWrite_matches] <;> rfl

theorem compareBody_matches (ctx : Context) (op : Opcode) (i : Operands) :
    cCompareBody ctx op i = expectedCompareBody ctx op i := by
  have facts : cPackedNaTFact ctx.knownClear ctx.knownSet =
      packedNaTFactSpec ctx.knownClear ctx.knownSet :=
    funext (packedNaTFact_match ctx.knownClear ctx.knownSet)
  simp only [cCompareBody, expectedCompareBody, recipes_match, facts, compareNaT_matches]
  unfold resolve
  split <;> simp only [compareCompute_matches, natReads_matches]

end IA64Compare
