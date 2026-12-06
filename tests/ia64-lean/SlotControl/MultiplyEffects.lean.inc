/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.NormalScalarEffects

def unavailableBody (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    List AluSlotOp :=
  let exception := featureFault d 2
  let post := featureCompletion s o d
  match predicateGateSpec d.qp o.facts.predicate with
  | .direct => exception
  | .nullified => post
  | .skipWhen cond qp => [.predicateBranch cond qp] ++ exception ++ [.afterPredicate] ++ post

theorem unavailableShape (s : IA64Slot.State) (o : AluSlotOptions) (d : IA64Tcg.Slot) :
    unavailableFeatureSpec s o d = I29Effects.slotBefore d o ++ unavailableBody s o d := by
  unfold unavailableFeatureSpec unavailableBody
  change featurePrelude o d ++ _ = _
  cases predicateGateSpec d.qp o.facts.predicate <;>
    simp [featurePrelude, I29Effects.slotBefore, List.append_assoc]

end IA64Alu.NormalScalarEffects

namespace IA64Alu.MultiplyEffects
open FullDecodeSpec ValueEffects
open BooleanEffects (input boundGr temporaryRead)
open ArithmeticEffects (shiftRightValue shiftLeftValue ext32IsMask)
open PointerEffects (temporaryOutput)

def wordLow (x : Word) : Word := (x.extractLsb' 0 32).zeroExtend 64
def wordHigh (x : Word) : Word := (x.extractLsb' 32 32).zeroExtend 64

def result (tag : MultiplyWordOpcode) (i : IA64Tcg.Slot) (v : Values) : Word :=
  let left := input v i.r2
  let right := input v i.r3
  match tag with
  | .MPY4 => wordLow left * wordLow right
  | .MPYSHL4 => (wordHigh left * wordLow right) <<< 32#64

private theorem lowMask (v : Word) : v &&& 0xffffffff#64 = wordLow v := by
  unfold wordLow
  bv_decide

private theorem highMask (v : Word) : v >>> (32 : Word) = wordHigh v := by
  unfold wordHigh
  bv_decide

private theorem executeValue (tag : MultiplyWordOpcode) (o : AluSlotOptions)
    (i : IA64Tcg.Slot) (v : Values) :
    ∃ next, execute v (multiplyWordSpec tag o.valueCaps (.gr i.dst) (grInput i.r2) (grInput i.r3)) = some next ∧
      (∀ q, next (.gr q) = if q = i.dst then result tag i v else v (.gr q)) ∧
      (∀ row, next (.packedNaT row) = v (.packedNaT row)) := by
  cases tag
  case MPY4 =>
    simp only [multiplyWordSpec, List.append_assoc, sequence, ext32IsMask,
      Option.bind_some, boundGr, ShiftEffects.readTemporary, execute, operate, Option.bind,
      temporaryRead, result, lowMask]
    simp [write, ShiftEffects.inputTemporary]
  case MPYSHL4 =>
    simp only [multiplyWordSpec, List.append_assoc, sequence, ext32IsMask,
      shiftRightValue _ _ _ _ _ (temporaryOutput 0),
      shiftLeftValue _ _ _ _ _ (ArithmeticEffects.writableOutput i.dst),
      Option.bind_some, boundGr, ShiftEffects.readTemporary, execute, operate, Option.bind,
      temporaryRead, result, lowMask, highMask]
    simp [write, ShiftEffects.inputTemporary, highMask]

def resultNaT (i : IA64Tcg.Slot) (v : Values) : Bool := natBit v i.r2 || natBit v i.r3

private theorem executeBody (tag : MultiplyWordOpcode) (o : AluSlotOptions)
    (i : IA64Tcg.Slot) (v : Values) (live : i.dst ≠ 0) (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v (multiplyWordBodySpec tag i o) = some next ∧
      visible next =
        (fun r => if r = i.dst then result tag i v else v (.gr r),
         fun r => if r = i.dst then resultNaT i v else natBit v r) := by
  obtain ⟨stage, done, grs, packed⟩ := executeValue tag o i v
  have nats (r : AluGR) : natBit stage r = natBit v r := by
    simp only [natBit, bankArg, packed]
  have cached : soundFacts o.masksClear o.masksSet stage := by
    intro r
    exact (nats r).symm ▸ sound r
  obtain ⟨next, after, effect⟩ := ordinaryBinaryNaT o.valueCaps o.masksDirty i.dst i.r2 i.r3
    stage o.masksClear o.masksSet live cached
  refine ⟨next, ?_, ?_⟩
  · simp only [multiplyWordBodySpec, if_neg live, sequence, done, Option.bind]
    exact after
  · simp [effect, sdNatOr, resultNaT, grs, nats]

end IA64Alu.MultiplyEffects

namespace IA64Alu.MultiplyEffects
open FullDecodeSpec FullDecodeImplementation ValueEffects
open IA64GenericTail (Abi ExitOptions)
open I29Effects (executeChosen selectedIssue valuesOnly slotBefore slotAfter)

def x2 (cpuid : Word) : Bool := cpuid.getLsbD 33

def publicationSpec (tag : MultiplyWordOpcode) (s : IA64Slot.State) (o : AluSlotOptions)
    (d : IA64Tcg.Slot) (cpuid : Word) : List AluSlotOp :=
  if x2 cpuid then slotSpec s o d (multiplyWordBodySpec tag d o) none
  else unavailableFeatureSpec s o d

private def exampleHigh (tag : MultiplyWordOpcode) : Word :=
  let cell : Word := match tag with | .MPY4 => 1 | .MPYSHL4 => 3
  (7#64 <<< 19#64) ||| (1#64 <<< 18#64) ||| (3#64 <<< 12#64) ||| (cell <<< 10#64)

def Family (tag : MultiplyWordOpcode) : Prop :=
  (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (multiplyWordFormat tag)
    (1#64 <<< 52#64) (exampleHigh tag) 1) ∧
  ∀ (state : IA64Slot.State) (host : IA64HelperEmitters.Host) (abi : Abi) (leave : ExitOptions)
    (site : Nat) (o : AluSlotOptions) (v : Values) (sof : BitVec 8)
    (low high ip : Word) (index : BitVec 2) (cpuid : Word),
    let d := multiplyWordFields tag (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cMultiplyWordSlot state opt cpuid tag low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (multiplyWordFormat tag)
      low high index →
    predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    actual = pub (publicationSpec tag state opt d cpuid) ∧ actual.isSome = true ∧
    (if x2 cpuid then
      ∃ pre issue post : List PublishedAluOp,
        actual = some (pre ++ issue ++ post) ∧
        pub (slotBefore d opt) = some pre ∧
        pub (normalIssueSpec opt d (multiplyWordBodySpec tag d opt)) = some issue ∧
        pub (slotAfter state d opt) = some post ∧
        executeChosen v (selectedIssue d opt (ScalarEffects.qualifier v d) sof) (valuesOnly issue) =
          some (NormalScalarEffects.reference (result tag) resultNaT d v sof)
     else
       actual = pub (slotBefore d opt ++ NormalScalarEffects.unavailableBody state opt d) ∧
       taken (ScalarEffects.qualifier v d) (predicateGateSpec d.qp opt.facts.predicate) =
         ScalarEffects.qualifier v d)

theorem proved (tag : MultiplyWordOpcode) : Family tag := by
  constructor
  · cases tag <;> simp [aBundleEncoding, multiplyWordFormat, formUnit, aEncoding,
      iMajorSeven, iSevenFields, slotBits, templateBits, validTemplate, templateUnit, exampleHigh]
  · intro state host abi leave site o v sof low high ip index cpuid
    dsimp only
    intro legal facts frameCache nats
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let d := multiplyWordFields tag (slotBits low high index) ip index
    let pub := publishSlot (expectedTail abi) opt leave site
    have source := (publishedMultiplyWord tag state opt cpuid low high ip index host abi leave site).1 legal
    have shape : multiplyWordSlotSpec state opt cpuid tag (slotBits low high index) ip index =
        publicationSpec tag state opt d cpuid := by
      cases bit : cpuid.getLsbD 33 <;> simp [multiplyWordSlotSpec, integerUnsupported,
        publicationSpec, x2, d, ← BitVec.getLsbD_eq_getElem, bit]
    have published := source.1.trans (congrArg pub shape)
    refine ⟨published, source.2, ?_⟩
    cases supported : x2 cpuid
    case true =>
      have schedule : publicationSpec tag state opt d cpuid =
          slotSpec state opt d (multiplyWordBodySpec tag d opt) none := if_pos supported
      have normalized := published.trans (congrArg pub schedule)
      simpa only [supported, if_true] using NormalScalarEffects.normalSlotEffect state opt d v sof
        (result tag) resultNaT (multiplyWordBodySpec tag d opt)
        (fun live => executeBody tag opt d v live nats) facts frameCache abi leave site _ normalized source.2
    case false =>
      have rejected : publicationSpec tag state opt d cpuid = unavailableFeatureSpec state opt d :=
        if_neg (by rw [supported]; decide)
      simp only [supported, Bool.false_eq_true, if_false]
      exact ⟨published.trans (congrArg pub (rejected.trans (NormalScalarEffects.unavailableShape state opt d))),
        predicateMatches _ _ _ facts⟩

theorem mpy4Family : Family .MPY4 := proved .MPY4
theorem mpyshl4Family : Family .MPYSHL4 := proved .MPYSHL4

end IA64Alu.MultiplyEffects
