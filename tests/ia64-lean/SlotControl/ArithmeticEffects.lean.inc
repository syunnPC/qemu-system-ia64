/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.ArithmeticEffects
open FullDecodeSpec ValueEffects
open BooleanEffects (input)

inductive Form where
  | add | addOne | adds | addl | sub | subOne | subImm
  deriving DecidableEq

def tag : Form → Opcode
  | .add => .ADD
  | .addOne => .ADD_ONE
  | .adds => .ADDS
  | .addl => .ADDL
  | .sub => .SUB
  | .subOne => .SUB_ONE
  | .subImm => .SUB_IMM

def result (f : Form) (v : Values) (d : IA64Tcg.Slot) : Word :=
  let a := input v d.r2
  let b := input v d.r3
  match f with
  | .add => a + b
  | .addOne => a + b + 1
  | .adds | .addl => d.imm + b
  | .sub => a - b
  | .subOne => a - b - 1
  | .subImm => d.imm - b

private theorem immediateAdd (caps : ValueCapabilities) (v : Values) (out src : ValueArgument)
    (word : Word) (output : ∀ w, out ≠ .constant w ∧ out ≠ .immediate w) :
    execute v (irValueSpec caps (.addi, [out, src, .immediate word])) =
      some (write (read v src + word) v out) := by
  simp only [irValueSpec, zeroFold]
  split
  · rename_i zero
    have id (a : Word) : a + 0#64 = a := by bv_decide
    rw [moveValue v out src output, zero]
    exact congrArg (fun x => some (write x v out)) (id (read v src)).symm
  · rfl

private theorem immediateSub (caps : ValueCapabilities) (v : Values) (out src : ValueArgument)
    (word : Word) (output : ∀ w, out ≠ .constant w ∧ out ≠ .immediate w) :
    execute v (irValueSpec caps (.subi, [out, src, .immediate word])) =
      some (write (read v src - word) v out) := by
  change execute v (irValueSpec caps (.addi, [out, src, .immediate (-word)])) = _
  rw [immediateAdd caps v out src _ output]
  have sub (a b : Word) : a + (-b) = a - b := BitVec.add_neg_eq_sub
  rw [sub]


def ordinaryIr (caps : ValueCapabilities) (form : Form) (i : IA64Tcg.Slot) :
    List IrValueInsn := (ordinaryValueSpec (tag form)).flatMap (irValueSpec caps ∘ bindValueOp i)

private theorem writableOutput (r : IA64Tcg.Reg) :
    ∀ w, ValueArgument.gr r ≠ .constant w ∧ ValueArgument.gr r ≠ .immediate w := by simp

theorem ordinaryValue (caps : ValueCapabilities) (form : Form) (i : IA64Tcg.Slot) (v : Values) :
    ∃ after, execute v (ordinaryIr caps form i) = some after ∧
      (∀ q, after (.gr q) = if q = i.dst then result form v i else v (.gr q)) ∧
      (∀ row, after (.packedNaT row) = v (.packedNaT row)) := by
  cases form <;>
    simp only [ordinaryIr, tag, ordinaryValueSpec, immediateLeft, step, List.flatMap_cons,
      List.flatMap_nil, Function.comp_apply, bindValueOp, List.map_cons, List.map_nil]
  all_goals
    try simp only [List.append_nil, sequence, immediateAdd _ _ _ _ _ (writableOutput i.dst),
      immediateSub _ _ _ _ _ (writableOutput i.dst)]
    try simp only [irValueSpec, one, moveSpec, reduceCtorEq, if_false, execute, operate, Option.bind_some,
      BooleanEffects.temporaryRetainsInput, BooleanEffects.temporaryRead, readConst]
    simp [result, BooleanEffects.boundGr, BooleanEffects.temporaryRetainsInput, BooleanEffects.temporaryRead,
      input, write, BitVec.add_comm]

end IA64Alu.ArithmeticEffects
namespace IA64Alu.ArithmeticEffects

open ValueEffects FullDecodeSpec
open BooleanEffects (input)

def fastIr (caps : ValueCapabilities) (form : Form) (i : IA64Tcg.Slot) : Option (List IrValueInsn) :=
  (fastValueSpec (tag form)).map (List.flatMap (irValueSpec caps ∘ bindValueOp i))

theorem fastValue (caps : ValueCapabilities) (form : Form) (i : IA64Tcg.Slot) (v : Values)
    (ops : List IrValueInsn) (selected : fastIr caps form i = some ops) :
    ∃ after, execute v ops = some after ∧
      (∀ q, after (.gr q) =
        if q = i.dst ∧ v (.pr i.qp) ≠ 0#64 then result form v i else v (.gr q)) ∧
      (∀ row, after (.packedNaT row) = v (.packedNaT row)) ∧
      (∀ qp, after (.pr qp) = v (.pr qp)) := by
  cases form <;>
    simp only [fastIr, tag, fastValueSpec, predicatedValue, Option.map, Option.map_some, Option.map_none,
      reduceCtorEq, Option.some.injEq, step, List.flatMap_cons, List.flatMap_nil, List.append_nil,
      Function.comp_apply, bindValueOp, List.map_cons, List.map_nil] at selected
  all_goals
    subst ops
    simp only [sequence, immediateAdd _ _ _ _ _ BooleanEffects.tempOutput]
    simp only [irValueSpec, one, execute, operate, Option.bind_some, readConst, BooleanEffects.temporaryRead]
    simp [BooleanEffects.boundGr, result, write, readGr, BitVec.add_comm]
    intro q
    by_cases h : q = i.dst <;> by_cases p : v (.pr i.qp) = 0#64 <;>
      simp [h, p, ValueEffects.read, write]

end IA64Alu.ArithmeticEffects
namespace IA64Alu.ArithmeticEffects

open ValueEffects FullDecodeSpec
open ScalarEffects (Semantics Laws)

def immediate : Form → Bool
  | .adds | .addl | .subImm => true
  | _ => false

def semantics (form : Form) : Semantics where
  opcode := tag form
  result := fun i v => result form v i
  resultNaT := fun i v => (if immediate form then false else natBit v i.r2) || natBit v i.r3

theorem ordinaryIssueLaw (form : Form) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) (dst : i.dst ≠ 0)
    (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v (ScalarEffects.ordinaryIssueOps (tag form) o i) = some next ∧
      visible next =
        (fun r => if r = i.dst then (semantics form).result i v else v (.gr r),
         fun r => if r = i.dst then (semantics form).resultNaT i v else natBit v r) := by
  obtain ⟨stage, done, grs, packed⟩ := ordinaryValue o.valueCaps form i v
  have nats (r : AluGR) : natBit stage r = natBit v r := by
    simp only [natBit, bankArg, packed]
  have cached : soundFacts o.masksClear o.masksSet stage := by
    intro r
    exact (nats r).symm ▸ sound r
  simp only [ScalarEffects.ordinaryIssueOps, if_neg dst, sequence]
  have ran : execute v (ScalarEffects.ordinaryValueOps (tag form) o i) = some stage := done
  rw [ran]
  cases h : immediate form
  case true =>
    have kind : ordinaryNatSpec (tag form) = .unary .optimized .right := by
      cases form <;> simp_all [immediate, tag, ordinaryNatSpec]
    obtain ⟨next, after, effect⟩ := unaryNaTCopy o.valueCaps o.masksDirty i.dst i.r3 i.r2
      stage o.masksClear o.masksSet dst cached
    exact ⟨next, by simpa only [Option.bind, kind] using after,
      by simp [semantics, effect, sdCopy, grs, nats, h]⟩
  case false =>
    have kind : ordinaryNatSpec (tag form) = .binary .optimized .left .right := by
      cases form <;> simp_all [immediate, tag, ordinaryNatSpec]
    obtain ⟨next, after, effect⟩ := ordinaryBinaryNaT o.valueCaps o.masksDirty i.dst i.r2 i.r3
      stage o.masksClear o.masksSet dst cached
    exact ⟨next, by simpa only [Option.bind, kind] using after,
      by simp [semantics, effect, sdNatOr, grs, nats, h]⟩

end IA64Alu.ArithmeticEffects

namespace IA64Alu.ArithmeticEffects

open ValueEffects FullDecodeSpec
open ScalarEffects (Laws)

private theorem fastIssueLaw (form : Form) (o : AluSlotOptions) (raw : Slot)
    (ip : Word) (index : BitVec 2) (v : Values) (ops : List IrValueInsn) :
    let i := sdmRecord (tag form) raw ip index
    ScalarEffects.fastIssueOps (tag form) o i = some ops →
    i.dst ≠ 0 → i.dst.val < 32 → soundFacts o.masksClear o.masksSet v →
    ∃ next, execute v ops = some next ∧
      visible next =
        (fun r => if r = i.dst ∧ v (.pr i.qp) ≠ 0#64 then (semantics form).result i v else v (.gr r),
         fun r => if r = i.dst ∧ v (.pr i.qp) ≠ 0#64 then (semantics form).resultNaT i v else natBit v r) := by
  let i := sdmRecord (tag form) raw ip index
  change ScalarEffects.fastIssueOps (tag form) o i = some ops → _
  intro selected live isStatic sound
  unfold ScalarEffects.fastIssueOps at selected
  cases h : fastValueSpec (tag form)
  · simp [h, Option.bind] at selected
  · rename_i schedule
    cases k : fastNaTKindSpec (tag form)
    · simp [h, k, Option.bind] at selected
    · rename_i kind
      simp only [h, k, pure, Option.pure_def] at selected
      let valOps := schedule.flatMap (irValueSpec o.valueCaps ∘ bindValueOp i)
      have stream : fastIr o.valueCaps form i = some valOps := by simp [fastIr, h, valOps]
      change some (valOps ++ emitPacked o.valueCaps
        (fastPackedNatSpec kind i.dst i.r2 i.r3 i.qp o.masksClear o.masksSet o.readOrder)) = some ops at selected
      have opsEq := Option.some.inj selected
      subst ops
      obtain ⟨stage, done, grs, packed, prs⟩ := fastValue o.valueCaps form i v valOps stream
      have nats (r : AluGR) : natBit stage r = natBit v r := by
        simp only [natBit, bankArg, packed]
      have cached : soundFacts o.masksClear o.masksSet stage := by
        intro r
        exact (nats r).symm ▸ sound r
      obtain ⟨next, after, effect⟩ := fastNaTResult o.valueCaps kind i.dst i.r2 i.r3 i.qp
        stage o.masksClear o.masksSet o.readOrder live isStatic cached
      have needed : requiredNaT kind stage i.r2 i.r3 = (semantics form).resultNaT i v := by
        cases form <;> simp [tag, fastNaTKindSpec] at k <;>
          subst kind <;> simp [requiredNaT, semantics, immediate, nats]
      refine ⟨next, ?_, ?_⟩
      · rw [sequence, done]
        exact after
      · simp only [effect, needed, prs, nats, grs, semantics, i]

def laws (form : Form) : Laws (semantics form) :=
  ⟨ordinaryIssueLaw form, fastIssueLaw form⟩

end IA64Alu.ArithmeticEffects
namespace IA64Alu.ArithmeticEffects

open ValueEffects FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open I29Effects (executeChosen valuesOnly slotBefore slotAfter)

inductive FamilyName where
  | add | sub
  deriving DecidableEq

def family : Form → FamilyName
  | .add | .addOne | .adds | .addl => .add
  | .sub | .subOne | .subImm => .sub

-- Vol. 3 §§4.2.1.1–4.2.1.3 and Appendix B. The I slot starts at
-- bundle bit 46; GR1 is selected in the lower word, and opcode bits
-- are placed separately in the upper word.
def exampleHigh : Form → Word
  | .add => 8#64 <<< 19#64
  | .addOne => (8#64 <<< 19#64) ||| (1#64 <<< 9#64)
  | .adds => (8#64 <<< 19#64) ||| (2#64 <<< 16#64)
  | .addl => 9#64 <<< 19#64
  | .sub => (8#64 <<< 19#64) ||| (1#64 <<< 11#64) ||| (1#64 <<< 9#64)
  | .subOne => (8#64 <<< 19#64) ||| (1#64 <<< 11#64)
  | .subImm => (8#64 <<< 19#64) ||| (9#64 <<< 11#64) ||| (1#64 <<< 9#64)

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

theorem arithmeticFamily (name : FamilyName) : Family name := by
  constructor
  · intro form _
    exact legalExample form
  · intro form _ state host abi leave site o v sof low high ip index
    dsimp only
    intro assigned fact sofCache natCache
    exact ScalarEffects.slotEffects (semantics form) (laws form) state host abi leave site o v sof
      low high ip index assigned fact sofCache natCache

theorem addFamily : Family .add := arithmeticFamily .add
theorem subFamily : Family .sub := arithmeticFamily .sub

end IA64Alu.ArithmeticEffects
