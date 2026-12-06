/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.BooleanEffects

open ValueEffects FullDecodeSpec

inductive Form where
  | andR | andI | andcmR | andcmI | orR | orI | xorR | xorI
  deriving DecidableEq

def tag : Form → Opcode
  | .andR => .AND
  | .andI => .AND_IMM
  | .andcmR => .ANDCM
  | .andcmI => .ANDCM_IMM
  | .orR => .OR
  | .orI => .OR_IMM
  | .xorR => .XOR
  | .xorI => .XOR_IMM

def input (v : Values) (r : IA64Tcg.Reg) : Word :=
  if r = 0 then 0 else v (.gr r)

-- Intel SDM Vol. 3, "and", "andcm", "or", and "xor".
def result (form : Form) (i : IA64Tcg.Slot) (v : Values) : Word :=
  let left := input v i.r2
  let right := input v i.r3
  match form with
  | .andR => left &&& right
  | .andI => i.imm &&& right
  | .andcmR => left &&& ~~~right
  | .andcmI => i.imm &&& ~~~right
  | .orR => left ||| right
  | .orI => i.imm ||| right
  | .xorR => left ^^^ right
  | .xorI => i.imm ^^^ right

private theorem boundGr (v : Values) (r : IA64Tcg.Reg) :
    ValueEffects.read v (grInput r) = input v r := by
  unfold grInput input
  split <;> rfl

private theorem temporaryRetainsInput (w : Word) (v : Values) (n : Nat) (r : IA64Tcg.Reg) :
    ValueEffects.read (write w v (.temporary n)) (grInput r) = ValueEffects.read v (grInput r) := by
  unfold grInput
  split <;> rfl

private theorem temporaryRead (w : Word) (v : Values) (n m : Nat) :
    ValueEffects.read (write w v (.temporary n)) (.temporary m) =
      if m = n then w else v (.temporary m) := by
  simp [ValueEffects.read, write]

def ordinaryIr (caps : ValueCapabilities) (form : Form) (i : IA64Tcg.Slot) :
    List IrValueInsn := (ordinaryValueSpec (tag form)).flatMap (irValueSpec caps ∘ bindValueOp i)

theorem ordinaryValue (caps : ValueCapabilities) (form : Form) (i : IA64Tcg.Slot) (v : Values) :
    ∃ after, execute v (ordinaryIr caps form i) = some after ∧
      (∀ q, after (.gr q) = if q = i.dst then result form i v else v (.gr q)) ∧
      (∀ row, after (.packedNaT row) = v (.packedNaT row)) := by
  cases form <;>
    simp only [ordinaryIr, tag, ordinaryValueSpec, immediateLeft, step, List.flatMap_cons,
      List.flatMap_nil, Function.comp_apply, bindValueOp, List.map_cons, List.map_nil]
  all_goals
    simp only [List.append_nil, sequence, complementValue]
    simp only [irValueSpec, one, moveSpec, reduceCtorEq, if_false, execute, operate, Option.bind_some,
      temporaryRetainsInput, temporaryRead, readConst]
    simp [result, boundGr, temporaryRetainsInput, temporaryRead, input, write]

private theorem tempOutput : ∀ w, ValueArgument.temporary 0 ≠ .constant w ∧
    ValueArgument.temporary 0 ≠ .immediate w := by simp

private theorem executeImmediateAnd (caps : ValueCapabilities) (v : Values)
    (src : ValueArgument) (immediate : Word) (bits : BitVec 8)
    (correct : immediate = bits.signExtend 64) :
    execute v (irValueSpec caps (.andi, [.temporary 0, src, .immediate immediate])) =
      some (write (ValueEffects.read v src &&& immediate) v (.temporary 0)) := by
  rw [correct]
  exact immediateAndValue caps v _ src bits tempOutput

def fastIr (caps : ValueCapabilities) (form : Form) (i : IA64Tcg.Slot) :
    Option (List IrValueInsn) :=
  (fastValueSpec (tag form)).map (List.flatMap (irValueSpec caps ∘ bindValueOp i))

-- The old destination is read by movcond before its write, including when
-- the destination aliases either register source.
theorem fastValue (caps : ValueCapabilities) (form : Form) (i : IA64Tcg.Slot) (v : Values)
    (imm : BitVec 8) (encoding : i.imm = imm.signExtend 64)
    (ops : List IrValueInsn) (selected : fastIr caps form i = some ops) :
    ∃ after, execute v ops = some after ∧
      (∀ q, after (.gr q) =
        if q = i.dst ∧ v (.pr i.qp) ≠ 0 then result form i v else v (.gr q)) ∧
      (∀ row, after (.packedNaT row) = v (.packedNaT row)) ∧
      (∀ qp, after (.pr qp) = v (.pr qp)) := by
  cases form <;>
    simp only [fastIr, tag, fastValueSpec, predicatedValue, Option.map, Option.map_some, Option.map_none,
      reduceCtorEq, Option.some.injEq, step, List.flatMap_cons, List.flatMap_nil, List.append_nil,
      Function.comp_apply, bindValueOp, List.map_cons, List.map_nil] at selected
  all_goals
    subst ops
    simp only [sequence, executeImmediateAnd caps v _ _ imm encoding,
      immediateOrValue caps v _ _ _ tempOutput, immediateXorValue caps v _ _ _ tempOutput]
    simp only [irValueSpec, one, execute, operate, Option.bind_some, readConst, temporaryRead]
    simp [boundGr, result, write, readGr, BitVec.and_comm, BitVec.or_comm, BitVec.xor_comm]
    intro q
    by_cases h : q = i.dst <;> by_cases p : v (.pr i.qp) = 0 <;> simp [h, p, ValueEffects.read, write]

def immediateBits (raw : FullDecodeSpec.Slot) : BitVec 8 :=
  raw.extractLsb' 36 1 ++ raw.extractLsb' 13 7

theorem a3Immediate (form : Form) (raw : FullDecodeSpec.Slot) (ip : Word) (index : BitVec 2) :
    match form with
    | .andI | .andcmI | .orI | .xorI =>
      (sdmRecord (tag form) raw ip index).imm = (immediateBits raw).signExtend 64
    | _ => True := by
  cases form <;> trivial

open FullDecodeImplementation in
theorem selectedValueStreams (form : Form) (caps : ValueCapabilities)
    (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format (tag form)) low high index) :
    let d := sdmRecord (tag form) (slotBits low high index) ip index
    cBundleIrValueOps caps (tag form) low high ip index = some
      (if d.dst = 0 then [] else ordinaryIr caps form d, fastIr caps form d) := by
  exact bundleIrValueOps_match caps _ low high ip index encoding

end IA64Alu.BooleanEffects

namespace IA64Alu.BooleanEffects

open ValueEffects FullDecodeSpec

def isImmediate : Form → Bool
  | .andI | .andcmI | .orI | .xorI => true
  | _ => false

theorem ordinaryImmediateIssue (form : Form) (options : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) (immediate : isImmediate form = true) (dst : i.dst ≠ 0)
    (sound : soundFacts options.masksClear options.masksSet v) :
    let ops := ordinaryIr options.valueCaps form i ++
      emitPacked options.valueCaps (ordinaryPackedNaTSpec (ordinaryNatSpec (tag form))
        i.dst i.r2 i.r3 options.masksClear options.masksSet options.masksDirty)
    ∃ next, execute v ops = some next ∧
      visible next =
        (fun r => if r = i.dst then result form i v else v (.gr r),
         fun r => if r = i.dst then natBit v i.r3 else natBit v r) := by
  dsimp only
  have kind : ordinaryNatSpec (tag form) = .unary .optimized .right := by
    cases form <;> simp_all [isImmediate, tag, ordinaryNatSpec]
  obtain ⟨valueState, done, grs, packed⟩ := ordinaryValue options.valueCaps form i v
  have nats (r : AluGR) : natBit valueState r = natBit v r := by
    simp only [natBit, bankArg, packed]
  have cached : soundFacts options.masksClear options.masksSet valueState := by
    intro r
    exact (nats r).symm ▸ sound r
  obtain ⟨next, after, visibleNext⟩ :=
    unaryNaTCopy options.valueCaps options.masksDirty i.dst i.r3 i.r2
      valueState options.masksClear options.masksSet dst cached
  refine ⟨next, ?_, ?_⟩
  · rw [kind, sequence, done]
    exact after
  · simp [visibleNext, sdCopy, grs, nats]

end IA64Alu.BooleanEffects

namespace IA64Alu.BooleanEffects

open ValueEffects FullDecodeSpec

def resultNaT (form : Form) (i : IA64Tcg.Slot) (v : Values) : Bool :=
  (if isImmediate form then false else natBit v i.r2) || natBit v i.r3

theorem ordinaryIssue (form : Form) (options : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) (dst : i.dst ≠ 0) (sound : soundFacts options.masksClear options.masksSet v) :
    let ops := ordinaryIr options.valueCaps form i ++
      emitPacked options.valueCaps (ordinaryPackedNaTSpec (ordinaryNatSpec (tag form))
        i.dst i.r2 i.r3 options.masksClear options.masksSet options.masksDirty)
    ∃ next, execute v ops = some next ∧
      visible next =
        (fun r => if r = i.dst then result form i v else v (.gr r),
         fun r => if r = i.dst then resultNaT form i v else natBit v r) := by
  dsimp only
  cases immediate : isImmediate form
  case true =>
    simpa [resultNaT, immediate] using ordinaryImmediateIssue form options i v immediate dst sound
  case false =>
    have kind : ordinaryNatSpec (tag form) = .binary .optimized .left .right := by
      cases form <;> simp_all [isImmediate, tag, ordinaryNatSpec]
    obtain ⟨valueState, done, grs, packed⟩ := ordinaryValue options.valueCaps form i v
    have nats (r : AluGR) : natBit valueState r = natBit v r := by
      simp only [natBit, bankArg, packed]
    have cached : soundFacts options.masksClear options.masksSet valueState := by
      intro r
      exact (nats r).symm ▸ sound r
    obtain ⟨next, after, visibleNext⟩ :=
      ordinaryBinaryNaT options.valueCaps options.masksDirty i.dst i.r2 i.r3
        valueState options.masksClear options.masksSet dst cached
    refine ⟨next, ?_, ?_⟩
    · rw [kind, sequence, done]
      exact after
    · simp [visibleNext, sdNatOr, grs, nats, resultNaT, immediate]

end IA64Alu.BooleanEffects

namespace IA64Alu.BooleanEffects

open ValueEffects FullDecodeSpec FullDecodeImplementation

-- Body execution after the common qualifier and frame checks admit this
-- ordinary issue. The separate branchless path has the fastValue law.
theorem selectedOrdinaryIssue (form : Form) (options : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) (v : Values)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format (tag form)) low high index)
    (dst : (sdmRecord (tag form) (slotBits low high index) ip index).dst ≠ 0)
    (sound : soundFacts options.masksClear options.masksSet v) :
    let i := sdmRecord (tag form) (slotBits low high index) ip index
    ∃ ops next,
      cBundleOrdinaryBody options.valueCaps (tag form) low high ip index
          options.masksClear options.masksSet options.masksDirty = some ops ∧
      execute v ops = some next ∧
      visible next =
        (fun r => if r = i.dst then result form i v else v (.gr r),
         fun r => if r = i.dst then resultNaT form i v else natBit v r) := by
  dsimp only
  rw [bundleOrdinaryBody_match options.valueCaps (tag form) low high ip index
    options.masksClear options.masksSet options.masksDirty encoding, if_neg dst]
  obtain ⟨next, done, effect⟩ := ordinaryIssue form options _ v dst sound
  exact ⟨_, next, rfl, done, effect⟩

end IA64Alu.BooleanEffects

namespace IA64Alu.BooleanEffects

open ValueEffects FullDecodeSpec

def fastIssueOps (form : Form) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    Option (List IrValueInsn) := do
  let values ← fastIr o.valueCaps form i
  let kind ← fastNaTKindSpec (tag form)
  return values ++ emitPacked o.valueCaps (fastPackedNatSpec kind i.dst i.r2 i.r3 i.qp
    o.masksClear o.masksSet o.readOrder)

theorem fastIssue (form : Form) (o : AluSlotOptions) (i : IA64Tcg.Slot) (v : Values)
    (imm : BitVec 8) (encoding : i.imm = imm.signExtend 64)
    (ops : List IrValueInsn) (selected : fastIssueOps form o i = some ops)
    (dst : i.dst ≠ 0) (staticDst : i.dst.val < 32)
    (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v ops = some next ∧
      visible next =
        (fun r => if r = i.dst ∧ v (.pr i.qp) ≠ 0#64 then result form i v else v (.gr r),
         fun r => if r = i.dst ∧ v (.pr i.qp) ≠ 0#64 then resultNaT form i v else natBit v r) := by
  unfold fastIssueOps at selected
  cases h : fastIr o.valueCaps form i
  · simp [h, Option.bind] at selected
  · rename_i valOps
    cases k : fastNaTKindSpec (tag form)
    · simp [h, k, Option.bind] at selected
    · rename_i kind
      simp only [h, k, Option.bind, Option.some.injEq, pure, Option.pure_def] at selected
      change some (valOps ++ emitPacked o.valueCaps
        (fastPackedNatSpec kind i.dst i.r2 i.r3 i.qp o.masksClear o.masksSet o.readOrder)) = some ops at selected
      have opsEq := Option.some.inj selected
      subst ops
      obtain ⟨valueState, written, grs, packed, prs⟩ := fastValue o.valueCaps form i v imm encoding valOps h
      have nats (r : AluGR) : natBit valueState r = natBit v r := by
        simp only [natBit, bankArg, packed]
      have cached : soundFacts o.masksClear o.masksSet valueState := by
        intro r
        exact (nats r).symm ▸ sound r
      obtain ⟨next, after, effect⟩ := fastNaTResult o.valueCaps kind i.dst i.r2 i.r3 i.qp
        valueState o.masksClear o.masksSet o.readOrder dst staticDst cached
      have predUnchanged : valueState (.pr i.qp) = v (.pr i.qp) := prs _
      have expected : requiredNaT kind valueState i.r2 i.r3 = resultNaT form i v := by
        cases form <;> simp [tag, fastNaTKindSpec] at k <;>
          subst kind <;> simp [requiredNaT, resultNaT, isImmediate, nats]
      refine ⟨next, ?_, ?_⟩
      · rw [sequence, written]
        exact after
      · simp [effect, predUnchanged, expected, nats, grs]

end IA64Alu.BooleanEffects


namespace IA64Alu.BooleanEffects

open ValueEffects FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

def semantics (form : Form) : ScalarEffects.Semantics :=
  ⟨tag form, result form, resultNaT form⟩

private theorem immediateFormat (form : Form) (raw : Slot) (ip : Word) (index : BitVec 2) :
    (sdmRecord (tag form) raw ip index).imm =
      (if isImmediate form then immediateBits raw else 0#8).signExtend 64 := by
  cases form <;> rfl

def laws (form : Form) : ScalarEffects.Laws (semantics form) where
  ordinary := by
    intro o i v live sound
    simpa only [ScalarEffects.ordinaryIssueOps, ScalarEffects.ordinaryValueOps, ordinaryIr,
      if_neg live, semantics] using ordinaryIssue form o i v live sound
  fast := by
    intro o raw ip index v ops
    dsimp only [semantics]
    intro selected live isStatic sound
    let i := sdmRecord (tag form) raw ip index
    have kind : ScalarEffects.fastIssueOps (tag form) o i = fastIssueOps form o i := by
      unfold ScalarEffects.fastIssueOps fastIssueOps fastIr
      cases fastValueSpec (tag form) <;> rfl
    have written : fastIssueOps form o i = some ops := kind.symm.trans selected
    exact fastIssue form o i v _ (immediateFormat form raw ip index) ops written live isStatic sound

end IA64Alu.BooleanEffects


namespace IA64Alu.BooleanEffects

open ValueEffects FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open I29Effects (executeChosen valuesOnly slotBefore slotAfter)

inductive Operation where
  | and | andcm | or | xor

def formOf : Operation → Bool → Form
  | .and, false => .andR
  | .and, true => .andI
  | .andcm, false => .andcmR
  | .andcm, true => .andcmI
  | .or, false => .orR
  | .or, true => .orI
  | .xor, false => .xorR
  | .xor, true => .xorI

-- SDM Vol. 3, §§4.2.1.2–4.2.1.3, A1/A3. A legal MII I-slot witness with qp=0,
-- destination GR1, the A-format major, and this operation's extension bits.
def exampleHigh (op : Operation) (immediate : Bool) : Word :=
  let x2b : Word := match op with
    | .and => 0
    | .andcm => 1
    | .or => 2
    | .xor => 3
  let x4 : Word := if immediate then 11 else 3
  (8#64 <<< 19#64) ||| (x4 <<< 11#64) ||| (x2b <<< 9#64)

def Family (op : Operation) : Prop :=
  (∀ immediate : Bool, aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (format (tag (formOf op immediate))) (1#64 <<< 52#64) (exampleHigh op immediate) 1) ∧
  ∀ (immediate : Bool) (state : IA64Slot.State) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (o : AluSlotOptions) (v : Values)
    (sof : BitVec 8) (low high ip : Word) (index : BitVec 2),
    let form := formOf op immediate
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
      pub (issueSpec opt d (ScalarEffects.ordinaryIssueOps (tag form) opt d) (ScalarEffects.fastIssueOps (tag form) opt d)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      executeChosen v (ScalarEffects.bodyAdmission (tag form) opt d v sof) (valuesOnly body) =
        some (ScalarEffects.reference (semantics form) d v sof)

theorem booleanFamily (op : Operation) : Family op := by
  constructor
  · intro immediate
    cases op <;> cases immediate <;>
      simp [aBundleEncoding, templateBits, slotBits, templateUnit, validTemplate,
        formUnit, aUnit, aEncoding, formOf, tag, format, exampleHigh]
  · intro immediate state host abi leave site o v sof low high ip index
    dsimp only
    intro assigned fact sofCache natCache
    exact ScalarEffects.slotEffects (semantics (formOf op immediate)) (laws (formOf op immediate))
      state host abi leave site o v sof low high ip index assigned fact sofCache natCache

theorem andFamily : Family .and := booleanFamily .and
theorem andcmFamily : Family .andcm := booleanFamily .andcm
theorem orFamily : Family .or := booleanFamily .or
theorem xorFamily : Family .xor := booleanFamily .xor

end IA64Alu.BooleanEffects
