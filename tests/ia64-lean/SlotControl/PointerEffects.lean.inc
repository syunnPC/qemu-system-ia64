/- SPDX-License-Identifier: GPL-2.0-or-later -/

-- Vol. 3 addp4 / shladdp4 construction as concatenation of SDM fields.
namespace IA64Alu.ArithmeticEffects

open ValueEffects FullDecodeSpec

def pointerResult (a b : Word) : Word :=
  0#1 ++ b.extractLsb' 30 2 ++ 0#29 ++ (a + b).extractLsb' 0 32

private theorem pointerResultBits (a b : Word) :
    pointerResult a b =
      ((a + b) &&& 0x00000000ffffffff#64) ||| (((b >>> 30#64) &&& 3#64) <<< 61#64) := by
  unfold pointerResult
  bv_decide

private theorem ext32IsMask (caps : ValueCapabilities) (v : Values)
    (out src : ValueArgument) :
    execute v (irValueSpec caps (.ext32u, [out, src])) =
      some (write (read v src &&& 0x00000000ffffffff#64) v out) := by
  simp only [irValueSpec]
  split
  · change some (write (extract (read v src) 0#64 32#64) v out) = _
    have low (w : Word) : extract w 0#64 32#64 = w &&& 0x00000000ffffffff#64 := by
      unfold extract
      bv_decide
    rw [low]
  · rfl

end IA64Alu.ArithmeticEffects

namespace IA64Alu.ArithmeticEffects

open ValueEffects FullDecodeSpec

private theorem shiftLeftValue (caps : ValueCapabilities) (v : Values)
    (out src : ValueArgument) (word : Word)
    (output : ∀ w, out ≠ .constant w ∧ out ≠ .immediate w) :
    execute v (irValueSpec caps (.shli, [out, src, .immediate word])) =
      some (write (read v src <<< word) v out) := by
  simp only [irValueSpec, zeroFold]
  split
  · rename_i zero
    have id (a : Word) : a <<< 0#64 = a := by bv_decide
    rw [moveValue v out src output, zero]
    exact congrArg (fun x => some (write x v out)) (id (read v src)).symm
  · rfl

private theorem shiftRightValue (caps : ValueCapabilities) (v : Values)
    (out src : ValueArgument) (word : Word)
    (output : ∀ w, out ≠ .constant w ∧ out ≠ .immediate w) :
    execute v (irValueSpec caps (.shri, [out, src, .immediate word])) =
      some (write (read v src >>> word) v out) := by
  simp only [irValueSpec, zeroFold]
  split
  · rename_i zero
    have id (a : Word) : a >>> 0#64 = a := by bv_decide
    rw [moveValue v out src output, zero]
    exact congrArg (fun x => some (write x v out)) (id (read v src)).symm
  · rfl

end IA64Alu.ArithmeticEffects

namespace IA64Alu.PointerEffects
open ValueEffects FullDecodeSpec
open BooleanEffects (input)
open ArithmeticEffects (pointerResult)

inductive Form where
  | addp4R | addp4I | shladd | shladdp4

def tag : Form → Opcode
  | .addp4R => .ADDP4
  | .addp4I => .ADDP4_IMM
  | .shladd => .SHLADD
  | .shladdp4 => .SHLADDP4

def result (f : Form) (i : IA64Tcg.Slot) (v : Values) : Word :=
  let a := input v i.r2
  let b := input v i.r3
  match f with
  | .addp4R => pointerResult a b
  | .addp4I => pointerResult i.imm b
  | .shladd => (a <<< i.imm) + b
  | .shladdp4 => pointerResult (a <<< i.imm) b

private theorem temporaryOutput (n : Nat) :
    ∀ w, ValueArgument.temporary n ≠ .constant w ∧ ValueArgument.temporary n ≠ .immediate w := by simp

private theorem readTempInput (v : Values) (w : Word) (n : Nat) (r : IA64Tcg.Reg) :
    input (write w v (.temporary n)) r = input v r := by
  simp [input, write]

private theorem immediateAnd3 (caps : ValueCapabilities) (v : Values)
    (out src : ValueArgument) (valid : ∀ w, out ≠ .constant w ∧ out ≠ .immediate w) :
    execute v (irValueSpec caps (.andi, [out, src, .immediate 3#64])) =
      some (write (read v src &&& 3#64) v out) :=
  immediateAndValue caps v out src 3#8 valid

private theorem pointerExecution (caps : ValueCapabilities) (i : IA64Tcg.Slot)
    (v : Values) (aArg bArg : ValueArgument) (start : Nat)
    (a b : Word) (readA : read v aArg = a) (readB : read v bArg = b)
    (other : ∀ n, bArg ≠ .temporary n) :
    let lo := ValueArgument.temporary start
    let hi := ValueArgument.temporary (start + 1)
    let addend : List (ValueOp × List ValueArgument) :=
      [(.add, [lo, aArg, bArg]), (.ext32u, [lo, lo]), (.shri, [hi, bArg, .immediate 30#64]),
       (.andi, [hi, hi, .immediate 3#64]), (.shli, [hi, hi, .immediate 61#64]),
       (.or, [.gr i.dst, lo, hi])]
    ∃ after, execute v (addend.flatMap (irValueSpec caps)) = some after ∧
      (∀ q, after (.gr q) = if q = i.dst then pointerResult a b else v (.gr q)) ∧
      (∀ row, after (.packedNaT row) = v (.packedNaT row)) := by
  dsimp only
  simp only [List.flatMap_cons, List.flatMap_nil, List.append_nil, sequence]
  simp only [ArithmeticEffects.ext32IsMask, ArithmeticEffects.shiftRightValue _ _ _ _ _
      (temporaryOutput (start + 1)), immediateAnd3 _ _ _ _ (temporaryOutput (start + 1)),
    ArithmeticEffects.shiftLeftValue _ _ _ _ _ (temporaryOutput (start + 1))]
  simp only [irValueSpec, one, execute, operate, Option.bind_some, Option.bind, readA, readB,
    ArithmeticEffects.pointerResultBits, BooleanEffects.temporaryRead,
    readAfterOtherWrite _ _ _ _ (other start)]
  simp [write, BooleanEffects.temporaryRead]

end IA64Alu.PointerEffects

namespace IA64Alu.PointerEffects

open ValueEffects FullDecodeSpec
open BooleanEffects (input temporaryRetainsInput boundGr)

private theorem grInputNotTemp (r : IA64Tcg.Reg) (n : Nat) :
    grInput r ≠ .temporary n := by simp [grInput]; split <;> simp

private theorem pointerOrdinaryValue (form : Form) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) :
    ∃ after, execute v (ScalarEffects.ordinaryValueOps (tag form) o i) = some after ∧
      (∀ q, after (.gr q) = if q = i.dst then result form i v else v (.gr q)) ∧
      (∀ row, after (.packedNaT row) = v (.packedNaT row)) := by
  cases form
  case addp4R =>
    exact pointerExecution o.valueCaps i v (grInput i.r2) (grInput i.r3) 0 _ _
      (boundGr v i.r2) (boundGr v i.r3) (grInputNotTemp i.r3)
  case addp4I =>
    exact pointerExecution o.valueCaps i v (.constant i.imm) (grInput i.r3) 0 _ _
      (readConst v i.imm) (boundGr v i.r3) (grInputNotTemp i.r3)
  case shladd =>
    simp only [ScalarEffects.ordinaryValueOps, tag, ordinaryValueSpec, step,
      List.flatMap_cons, List.flatMap_nil, List.append_nil, Function.comp_apply, bindValueOp,
      List.map_cons, List.map_nil, sequence,
      ArithmeticEffects.shiftLeftValue _ _ _ _ _ (temporaryOutput 0)]
    simp only [Option.bind_some, irValueSpec, one, execute, operate, Option.bind,
      BooleanEffects.temporaryRead, temporaryRetainsInput, boundGr]
    simp [result, input, write]
  case shladdp4 =>
    let a := input v i.r2 <<< i.imm
    let stage := write a v (.temporary 0)
    have aRead : read stage (.temporary 0) = a := getWritten _ _ _
    have bRead : read stage (grInput i.r3) = input v i.r3 := by
      rw [show stage = write a v (.temporary 0) from rfl, temporaryRetainsInput, boundGr]
    obtain ⟨after, done, grs, packed⟩ :=
      pointerExecution o.valueCaps i stage (.temporary 0) (grInput i.r3) 1 a _
        aRead bRead (grInputNotTemp i.r3)
    refine ⟨after, ?_, ?_, ?_⟩
    · simp only [ScalarEffects.ordinaryValueOps, tag, ordinaryValueSpec, List.flatMap_cons,
        Function.comp_apply, bindValueOp, step, List.map_cons, List.map_nil, sequence,
        ArithmeticEffects.shiftLeftValue _ _ _ _ _ (temporaryOutput 0), boundGr, Option.bind_some]
      exact done
    · simpa [result, a, stage, write] using grs
    · simpa [stage, write] using packed

def semantics (form : Form) : ScalarEffects.Semantics where
  opcode := tag form
  result := result form
  resultNaT := fun i v =>
    (match form with | .addp4I => false | _ => natBit v i.r2) || natBit v i.r3

private theorem ordinaryIssueLaw (form : Form) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) (dst : i.dst ≠ 0) (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v (ScalarEffects.ordinaryIssueOps (tag form) o i) = some next ∧
      visible next =
        (fun r => if r = i.dst then (semantics form).result i v else v (.gr r),
         fun r => if r = i.dst then (semantics form).resultNaT i v else natBit v r) := by
  obtain ⟨stage, done, grs, packed⟩ := pointerOrdinaryValue form o i v
  have nats (r : AluGR) : natBit stage r = natBit v r := by
    simp only [natBit, bankArg, packed]
  have cached : soundFacts o.masksClear o.masksSet stage := by
    intro r
    exact (nats r).symm ▸ sound r
  simp only [ScalarEffects.ordinaryIssueOps, if_neg dst, sequence, done, Option.bind_some]
  cases form
  case addp4I =>
    obtain ⟨next, after, effect⟩ := unaryNaTCopy o.valueCaps o.masksDirty i.dst i.r3 i.r2
      stage o.masksClear o.masksSet dst cached
    exact ⟨next, after, by simp [semantics, effect, sdCopy, grs, nats]⟩
  case addp4R =>
    obtain ⟨next, after, effect⟩ := packedBinaryResult o.valueCaps o.masksDirty i.dst i.r2 i.r3
      stage o.masksClear o.masksSet dst cached
    exact ⟨next, after, by simp [semantics, effect, sdNatOr, grs, nats]⟩
  all_goals
    obtain ⟨next, after, effect⟩ := ordinaryBinaryNaT o.valueCaps o.masksDirty i.dst i.r2 i.r3
      stage o.masksClear o.masksSet dst cached
    exact ⟨next, after, by simp [semantics, effect, sdNatOr, grs, nats]⟩

def laws (form : Form) : ScalarEffects.Laws (semantics form) where
  ordinary := ordinaryIssueLaw form
  fast := by
    intro o raw ip index v ops
    dsimp only [semantics]
    intro selected
    cases form <;> simp [ScalarEffects.fastIssueOps, tag, fastValueSpec] at selected

end IA64Alu.PointerEffects

namespace IA64Alu.PointerEffects

open ValueEffects FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open I29Effects (executeChosen valuesOnly slotBefore slotAfter)

inductive FamilyName where
  | addp4 | shladd | shladdp4
  deriving DecidableEq

def family : Form → FamilyName
  | .addp4R | .addp4I => .addp4
  | .shladd => .shladd
  | .shladdp4 => .shladdp4

-- Vol. 3 §§4.2.1.1–4.2.1.2, A1, A2 and A4. I slot 1 starts
-- at bundle bit 46; GR1 is in the lower word and extensions are
-- in the upper word.
def exampleHigh : Form → Word
  | .addp4R => (8#64 <<< 19#64) ||| (2#64 <<< 11#64)
  | .addp4I => (8#64 <<< 19#64) ||| (3#64 <<< 16#64)
  | .shladd => (8#64 <<< 19#64) ||| (4#64 <<< 11#64)
  | .shladdp4 => (8#64 <<< 19#64) ||| (6#64 <<< 11#64)

private theorem legalExample (form : Form) :
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format (tag form)) (1#64 <<< 52#64) (exampleHigh form) 1 := by
  cases form <;> simp [aBundleEncoding, templateBits, slotBits, templateUnit, validTemplate,
    formUnit, aUnit, aEncoding, tag, format, exampleHigh]

def Family (name : FamilyName) : Prop :=
  (∀ form, family form = name →
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format (tag form)) (1#64 <<< 52#64) (exampleHigh form) 1) ∧
  ∀ (form : Form), family form = name →
  ∀ (state : IA64Slot.State) (host : IA64HelperEmitters.Host) (abi : Abi) (leave : ExitOptions)
    (site : Nat) (o : AluSlotOptions) (v : Values) (sof : BitVec 8)
    (low high ip : Word) (index : BitVec 2),
    let d := sdmRecord (tag form) (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cBundleSlotProgram state opt (tag form) low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format (tag form)) low high index →
    predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    ∃ pre body post : List PublishedAluOp,
      actual = some (pre ++ body ++ post) ∧
      pub (slotBefore d opt) = some pre ∧
      pub (issueSpec opt d (ScalarEffects.ordinaryIssueOps (tag form) opt d)
        (ScalarEffects.fastIssueOps (tag form) opt d)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      executeChosen v (ScalarEffects.bodyAdmission (tag form) opt d v sof) (valuesOnly body) =
        some (ScalarEffects.reference (semantics form) d v sof)

theorem pointerFamily (name : FamilyName) : Family name := by
  constructor
  · intro form _
    exact legalExample form
  · intro form _ state host abi leave site o v sof low high ip index
    dsimp only
    intro assigned fact sofCache natCache
    exact ScalarEffects.slotEffects (semantics form) (laws form) state host abi leave site o v sof
      low high ip index assigned fact sofCache natCache

theorem addp4Family : Family .addp4 := pointerFamily .addp4
theorem shladdFamily : Family .shladd := pointerFamily .shladd
theorem shladdp4Family : Family .shladdp4 := pointerFamily .shladdp4

end IA64Alu.PointerEffects
