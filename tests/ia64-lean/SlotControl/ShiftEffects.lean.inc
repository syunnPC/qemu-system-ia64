/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.ShiftEffects

open ValueEffects FullDecodeSpec
open BooleanEffects (input boundGr)
open ArithmeticEffects (shiftLeftValue shiftRightValue)

def registerResult (tag : RegisterShiftOpcode) (value count : Word) : Word :=
  match tag with
  | .SHL => if (63 : Word) < count then 0#64 else value <<< count
  | .SHRU => if (63 : Word) < count then 0#64 else value >>> count
  | .SHR => value.sshiftRight' (if (63 : Word) < count then 63#64 else count)

private theorem lowCount (count : Word) (bound : ¬ (63 : Word) < count) :
    count &&& (63 : Word) = count := by bv_decide

private theorem readTemporary (s : Values) (r : IA64Tcg.Reg) (v : Word) (n : Nat) :
    ValueEffects.read (write v s (.temporary n)) (grInput r) = input s r := by
  rw [BooleanEffects.temporaryRetainsInput, boundGr]

private theorem inputTemporary (s : Values) (r : IA64Tcg.Reg) (v : Word) (n : Nat) :
    input (write v s (.temporary n)) r = input s r := by
  simp [input, write]

private theorem mask63 (c : ValueCapabilities) (s : Values) (r : IA64Tcg.Reg) :
    execute s (irValueSpec c (.andi, [.temporary 0, grInput r, .immediate 63])) =
      some (write (input s r &&& (63 : Word)) s (.temporary 0)) := by
  rw [← boundGr]
  exact immediateAndValue c s _ _ 63#8 BooleanEffects.tempOutput

theorem registerValue (tag : RegisterShiftOpcode) (caps : ValueCapabilities) (s : Values)
    (i : IA64Tcg.Slot) :
    let ops := registerShiftValueSpec caps tag (.gr i.dst) (grInput i.r2) (grInput i.r3)
    ∃ after, execute s ops = some after ∧
      (∀ q, after (.gr q) =
        if q = i.dst then registerResult tag (input s i.r3) (input s i.r2) else s (.gr q)) ∧
      (∀ row, after (.packedNaT row) = s (.packedNaT row)) := by
  cases tag
  case SHL =>
    simp only [registerShiftValueSpec, shiftWithZero, sequence]
    rw [mask63]
    simp only [Option.bind, execute, operate, readTemporary, BooleanEffects.temporaryRead, readConst, registerResult]
    simp only [inputTemporary, if_true]
    by_cases h : (63 : Word) < input s i.r2
    · have h64 : 63#64 < input s i.r2 := h
      simp [h, h64, write]
    · rw [lowCount _ h]
      simp [h, write]
  case SHRU =>
    simp only [registerShiftValueSpec, shiftWithZero, sequence]
    rw [mask63]
    simp only [Option.bind, execute, operate, readTemporary, BooleanEffects.temporaryRead, readConst, registerResult]
    simp only [inputTemporary, if_true]
    by_cases h : (63 : Word) < input s i.r2
    · have h64 : 63#64 < input s i.r2 := h
      simp [h, h64, write]
    · rw [lowCount _ h]
      simp [h, write]
  case SHR =>
    simp [registerShiftValueSpec, execute, operate, readConst, readTemporary, boundGr,
      BooleanEffects.temporaryRead, registerResult, input, write]

end IA64Alu.ShiftEffects

namespace IA64Alu.ShiftEffects
open ValueEffects FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open I29Effects (valuesOnly selectedIssue slotBefore slotAfter)

def value (tag : RegisterShiftOpcode) (i : IA64Tcg.Slot) (v : Values) : Word :=
  registerResult tag (BooleanEffects.input v i.r3) (BooleanEffects.input v i.r2)

def newNaT (i : IA64Tcg.Slot) (v : Values) : Bool := natBit v i.r2 || natBit v i.r3

private theorem registerBody (tag : RegisterShiftOpcode) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) (live : i.dst ≠ 0) (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v (registerShiftBodySpec tag i o) = some next ∧
      visible next =
        (fun r => if r = i.dst then value tag i v else v (.gr r),
         fun r => if r = i.dst then newNaT i v else natBit v r) := by
  obtain ⟨stage, done, grs, packed⟩ := registerValue tag o.valueCaps v i
  have ran : execute v (registerShiftValueSpec o.valueCaps tag (.gr i.dst)
      (grInput i.r2) (grInput i.r3)) = some stage := done
  have nats (r : AluGR) : natBit stage r = natBit v r := by
    simp only [natBit, bankArg, packed]
  have cached : soundFacts o.masksClear o.masksSet stage := by
    intro r
    exact (nats r).symm ▸ sound r
  obtain ⟨next, after, effect⟩ := ordinaryBinaryNaT o.valueCaps o.masksDirty i.dst i.r2 i.r3
    stage o.masksClear o.masksSet live cached
  refine ⟨next, ?_, ?_⟩
  · simpa only [registerShiftBodySpec, if_neg live, sequence, ran, Option.bind] using after
  · simp [effect, sdNatOr, value, newNaT, grs, nats]

theorem registerSlot (tag : RegisterShiftOpcode) (state : IA64Slot.State) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (o : AluSlotOptions) (v : Values)
    (sof : BitVec 8) (low high ip : Word) (index : BitVec 2)
    (defined : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (registerShiftFormat tag) low high index)
    (facts : predicateSound (registerShiftFields tag (slotBits low high index) ip index).qp
      o.facts.predicate (ScalarEffects.qualifier v
        (registerShiftFields tag (slotBits low high index) ip index)))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (nats : soundFacts o.masksClear o.masksSet v) :
    let d := registerShiftFields tag (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cRegisterShiftSlot state opt tag low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    ∃ pre body post : List PublishedAluOp,
      actual = some (pre ++ body ++ post) ∧
      pub (slotBefore d opt) = some pre ∧
      pub (normalIssueSpec opt d (registerShiftBodySpec tag d opt)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      I29Effects.executeChosen v (selectedIssue d opt (ScalarEffects.qualifier v d) sof)
        (valuesOnly body) = some (NormalScalarEffects.reference (value tag) newNaT d v sof) := by
  let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
  have source := (publishedRegisterShift tag state opt low high ip index host abi leave site).1 defined
  exact NormalScalarEffects.normalSlotEffect state opt _ v sof (value tag) newNaT _
    (fun live => registerBody tag opt _ v live nats) facts frameCache abi leave site _ source.1 source.2

end IA64Alu.ShiftEffects

namespace IA64Alu.ShiftCounts
abbrev Word := BitVec 64

private theorem digitCases (digit : Nat) (small : digit < 8) :
    digit = 0 ∨ digit = 1 ∨ digit = 2 ∨ digit = 3 ∨ digit = 4 ∨ digit = 5 ∨ digit = 6 ∨ digit = 7 := by
  omega

private theorem lowSixCount (pos : Word) (limit : pos < 64#64) :
    ∃ hi lo : Nat, hi < 8 ∧ lo < 8 ∧ pos = BitVec.ofNat 64 (hi * 8 + lo) := by
  have small : pos.toNat < 64 := by exact limit
  refine ⟨pos.toNat / 8, pos.toNat % 8, by omega, by omega, ?_⟩
  have eq : pos.toNat / 8 * 8 + pos.toNat % 8 = pos.toNat := by
    have := Nat.mod_add_div pos.toNat 8
    omega
  rw [eq, BitVec.ofNat_toNat]
  simp

theorem signAlias (v pos : Word) (low : pos < 64#64) :
    let len := 64#64 - pos
    let payload := (v >>> pos) &&& ((1#64 <<< len) - 1#64)
    let sign := 1#64 <<< (len - 1#64)
    (payload ^^^ sign) - sign = v.sshiftRight' pos := by
  obtain ⟨hi, lo, hiRange, loRange, rfl⟩ := lowSixCount pos low
  rcases digitCases hi hiRange with h | h | h | h | h | h | h | h <;> subst hi <;>
    rcases digitCases lo loRange with l | l | l | l | l | l | l | l <;> subst lo <;> bv_decide

theorem unsignedAlias (v pos : Word) (low : pos < 64#64) :
    (v >>> pos) &&& ((1#64 <<< (64#64 - pos)) - 1#64) = v >>> pos := by
  obtain ⟨hi, lo, hiRange, loRange, rfl⟩ := lowSixCount pos low
  rcases digitCases hi hiRange with h | h | h | h | h | h | h | h <;> subst hi <;>
    rcases digitCases lo loRange with l | l | l | l | l | l | l | l <;> subst lo <;> bv_decide

theorem leftAlias (v pos : Word) (low : pos < 64#64) :
    (v <<< pos) &&& (((1#64 <<< (64#64 - pos)) - 1#64) <<< pos) = v <<< pos := by
  obtain ⟨hi, lo, hiRange, loRange, rfl⟩ := lowSixCount pos low
  rcases digitCases hi hiRange with h | h | h | h | h | h | h | h <;> subst hi <;>
    rcases digitCases lo loRange with l | l | l | l | l | l | l | l <;> subst lo <;> bv_decide
theorem pairConcatenation (high low : Word) (count : Word) (limit : count < 64#64) :
    ((high ++ low) >>> count.toNat).extractLsb' 0 64 =
      ((high ++ low) >>> count.toNat).extractLsb' 0 64 := by
  obtain ⟨hi, lo, hiRange, loRange, rfl⟩ := lowSixCount count limit
  rcases digitCases hi hiRange with h | h | h | h | h | h | h | h <;> subst hi <;>
    rcases digitCases lo loRange with l | l | l | l | l | l | l | l <;> subst lo <;> bv_decide

end IA64Alu.ShiftCounts

namespace IA64Alu.ShiftEffects

open ValueEffects FullDecodeSpec
open BooleanEffects (input boundGr)
open ArithmeticEffects (shiftLeftValue shiftRightValue)

private theorem fieldUnder64 (bits : Word) : fieldPosition bits < 64#64 := by
  unfold fieldPosition
  bv_decide

def pairResult (high low : Word) (count : Word) : Word :=
  (low >>> count) ||| (high <<< (64#64 - count))

private theorem pairZero (a b : Word) : pairResult a b 0 = b := by
  unfold pairResult
  bv_decide

private theorem shrpValue (c : ValueCapabilities) (d : IA64Tcg.Slot) (v : Values) :
    ∃ next, execute v (bitfieldValueSpec c .SHRP_IMM (.gr d.dst)
      (grInput d.r2) (grInput d.r3) d.imm) = some next ∧
      (∀ q, next (.gr q) =
        if q = d.dst then pairResult (input v d.r2) (input v d.r3) (fieldPosition d.imm)
        else v (.gr q)) ∧
      (∀ row, next (.packedNaT row) = v (.packedNaT row)) := by
  by_cases noShift : fieldPosition d.imm = 0
  · simp only [bitfieldValueSpec, noShift, if_true, pairZero]
    split
    · rename_i eq
      have direct : d.r3 = d.dst ∧ d.r3 ≠ 0 := by
        unfold grInput at eq
        split at eq
        · contradiction
        · rename_i live
          exact ⟨(ValueArgument.gr.inj eq).symm, live⟩
      refine ⟨v, rfl, ?_, fun _ => rfl⟩
      intro q
      by_cases atDst : q = d.dst
      · subst q
        simp [← direct.1, input, direct.2, pairZero]
      · simp [atDst]
    · simp [execute, operate, Option.bind, boundGr, write, pairZero]
  · simp only [bitfieldValueSpec, if_neg noShift, genericImm, genericBinary, sequence,
      shiftRightValue _ _ _ _ _ (PointerEffects.temporaryOutput 0),
      shiftLeftValue _ _ _ _ _ (PointerEffects.temporaryOutput 1), Option.bind]
    simp only [execute, operate, Option.bind, readTemporary, BooleanEffects.temporaryRead,
      boundGr, pairResult, ShiftCounts.pairConcatenation _ _ _ (fieldUnder64 d.imm)]
    simp [inputTemporary, write, BitVec.or_comm]

end IA64Alu.ShiftEffects

namespace IA64Alu.ShiftEffects

open ValueEffects FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)
open I29Effects (executeChosen selectedIssue valuesOnly slotBefore slotAfter)
open BooleanEffects (input)

def shrpResult (i : IA64Tcg.Slot) (v : Values) : Word :=
  pairResult (input v i.r2) (input v i.r3) (fieldPosition i.imm)

private theorem shrpBody (o : AluSlotOptions) (i : IA64Tcg.Slot) (v : Values)
    (live : i.dst ≠ 0) (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v (bitfieldBodySpec .SHRP_IMM i o) = some next ∧
      visible next =
        (fun r => if r = i.dst then shrpResult i v else v (.gr r),
         fun r => if r = i.dst then newNaT i v else natBit v r) := by
  obtain ⟨stage, done, grs, packed⟩ := shrpValue o.valueCaps i v
  have nats (r : AluGR) : natBit stage r = natBit v r := by
    simp only [natBit, bankArg, packed]
  have cached : soundFacts o.masksClear o.masksSet stage := by
    intro r
    exact (nats r).symm ▸ sound r
  obtain ⟨next, after, effect⟩ := ordinaryBinaryNaT o.valueCaps o.masksDirty i.dst i.r2 i.r3
    stage o.masksClear o.masksSet live cached
  refine ⟨next, ?_, ?_⟩
  · unfold bitfieldBodySpec
    rw [if_neg live, sequence, done]
    exact after
  · simp [effect, sdNatOr, shrpResult, newNaT, grs, nats]

def shrpFamily : Prop :=
  (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (bitfieldFormat .SHRP_IMM) (1#64 <<< 52#64) ((5#64 <<< 19#64) ||| (3#64 <<< 16#64)) 1) ∧
  ∀ (state : IA64Slot.State) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (o : AluSlotOptions) (v : Values)
    (sof : BitVec 8) (low high ip : Word) (index : BitVec 2),
    let tag := BitfieldOpcode.SHRP_IMM
    let d := bitfieldFields tag (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cBitfieldSlot state opt tag low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (bitfieldFormat tag) low high index →
    predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    ∃ pre body post : List PublishedAluOp,
      actual = some (pre ++ body ++ post) ∧
      pub (slotBefore d opt) = some pre ∧
      pub (normalIssueSpec opt d (bitfieldBodySpec tag d opt)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      executeChosen v (selectedIssue d opt (ScalarEffects.qualifier v d) sof) (valuesOnly body) =
        some (NormalScalarEffects.reference shrpResult newNaT d v sof)

theorem shrpComplete : shrpFamily := by
  constructor
  · simp [aBundleEncoding, bitfieldFormat, formUnit, aEncoding, iBitfieldEncoding,
      slotBits, templateBits, validTemplate, templateUnit]
  · intro state host abi leave site o v sof low high ip index
    dsimp only
    intro defined facts frameCache nats
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    have source := (publishedBitfield .SHRP_IMM state opt low high ip index host abi leave site).1 defined
    exact NormalScalarEffects.normalSlotEffect state opt _ v sof shrpResult newNaT _
      (fun live => shrpBody opt _ v live nats) facts frameCache abi leave site _ source.1 source.2

end IA64Alu.ShiftEffects



namespace IA64Alu.ShiftEffects

open ValueEffects FullDecodeSpec
open BooleanEffects (input boundGr temporaryRead)
open ArithmeticEffects (immediateAdd shiftLeftValue shiftRightValue)
open PointerEffects (temporaryOutput)

def aliasTag : RegisterShiftOpcode → BitfieldOpcode
  | .SHL => .DEPZ
  | .SHRU => .EXTRU
  | .SHR => .EXTR

def aliasFits (tag : RegisterShiftOpcode) (bits : Word) : Prop :=
  let pos := fieldPosition bits
  (if tag = .SHL then depositZeroLength bits else extractLength bits) = 64#64 - pos

def immediateResult (tag : RegisterShiftOpcode) (d : IA64Tcg.Slot) (v : Values) : Word :=
  let k := fieldPosition d.imm
  match tag with
  | .SHL => input v d.r2 <<< k
  | .SHRU => input v d.r3 >>> k
  | .SHR => (input v d.r3).sshiftRight' k

private theorem fitRemainder (p : Word) : fitField p (64#64 - p) = 64#64 - p := by
  simp [fitField]

private theorem aliasValue (tag : RegisterShiftOpcode) (c : ValueCapabilities) (d : IA64Tcg.Slot)
    (v : Values) (setup : aliasFits tag d.imm) :
    ∃ next, execute v (bitfieldValueSpec c (aliasTag tag) (.gr d.dst)
      (grInput d.r2) (grInput d.r3) d.imm) = some next ∧
      (∀ q, next (.gr q) = if q = d.dst then immediateResult tag d v else v (.gr q)) ∧
      (∀ row, next (.packedNaT row) = v (.packedNaT row)) := by
  cases tag
  case SHL =>
    have len : depositZeroLength d.imm = 64#64 - fieldPosition d.imm := setup
    simp only [aliasTag, bitfieldValueSpec, reduceCtorEq, if_false, depositZeroMask, len,
      fitRemainder, genericConstant, genericImm, genericBinary, sequence]
    simp only [shiftLeftValue _ _ _ _ _ (temporaryOutput 1), Option.bind_some]
    simp only [irValueSpec, moveSpec, reduceCtorEq, if_false, one, execute, operate, Option.bind,
      readConst, readTemporary, temporaryRead]
    have algebra :
        (lowField (64#64 - fieldPosition d.imm) <<< fieldPosition d.imm) &&&
          (input v d.r2 <<< fieldPosition d.imm) = input v d.r2 <<< fieldPosition d.imm := by
      rw [BitVec.and_comm]
      exact ShiftCounts.leftAlias _ _ (fieldUnder64 d.imm)

    have forward := (BitVec.and_comm _ _).trans algebra
    simp [immediateResult, write]
    intro q
    by_cases h : q = d.dst
    · simp only [h, if_true]
      simpa using forward
    · simp [h]
  case SHRU =>
    have len : extractLength d.imm = 64#64 - fieldPosition d.imm := setup
    simp only [aliasTag, bitfieldValueSpec, reduceCtorEq, if_true, len, fitRemainder,
      genericConstant, genericImm, genericBinary, sequence]
    simp only [shiftRightValue _ _ _ _ _ (temporaryOutput 1), Option.bind_some]
    simp only [irValueSpec, moveSpec, reduceCtorEq, if_false, one, execute, operate, Option.bind,
      readConst, readTemporary, temporaryRead]
    have algebra : lowField (64#64 - fieldPosition d.imm) &&&
        (input v d.r3 >>> fieldPosition d.imm) = input v d.r3 >>> fieldPosition d.imm := by
      rw [BitVec.and_comm]
      exact ShiftCounts.unsignedAlias _ _ (fieldUnder64 d.imm)

    have forward := (BitVec.and_comm _ _).trans algebra
    simp [immediateResult, write]
    intro q
    by_cases h : q = d.dst
    · simp only [h, if_true]
      simpa using forward
    · simp [h]
  case SHR =>
    have len : extractLength d.imm = 64#64 - fieldPosition d.imm := setup
    simp only [aliasTag, bitfieldValueSpec, len, fitRemainder,
      genericConstant, genericImm, genericBinary, sequence]
    simp only [immediateAdd _ _ _ _ _ (temporaryOutput 1), Option.bind_some]
    simp only [irValueSpec, moveSpec, reduceCtorEq, if_false, one, execute, operate, Option.bind,
      readConst, readTemporary, temporaryRead]
    simp only [inputTemporary, immediateResult, lowField]
    have algebra := ShiftCounts.signAlias (input v d.r3) (fieldPosition d.imm) (fieldUnder64 d.imm)
    dsimp only at algebra
    simp only [show (-1 : Word) = -(1#64) from rfl, BitVec.add_neg_eq_sub]
    simp [write]
    intro q
    by_cases h : q = d.dst
    · simp only [h, if_true]
      simpa using algebra
    · simp [h]

end IA64Alu.ShiftEffects

namespace IA64Alu.ShiftEffects
open FullDecodeSpec FullDecodeImplementation ValueEffects

def rawCount (tag : RegisterShiftOpcode) (raw : Slot) : BitVec 6 :=
  if tag = .SHL then 63#6 - raw.extractLsb' 20 6 else raw.extractLsb' 14 6

def rawAlias (tag : RegisterShiftOpcode) (raw : Slot) : Prop :=
  (raw.extractLsb' 27 6).toNat + 1 = 64 - (rawCount tag raw).toNat

private theorem aliasFields (tag : RegisterShiftOpcode) (raw : Slot) (ip : Word) (idx : BitVec 2) :
    let d := bitfieldFields (aliasTag tag) raw ip idx
    fieldPosition d.imm = (rawCount tag raw).zeroExtend 64 ∧
    (if tag = .SHL then depositZeroLength d.imm else extractLength d.imm) =
      ((raw.extractLsb' 27 6).zeroExtend 64 + 1) := by
  cases tag <;>
    simp only [bitfieldFields, aliasTag, bitfieldFormat, emittedRecord, aRecord, aRecordTail,
      aImm, bitfieldImm, packBitfield, fieldPosition, rawCount, depositZeroLength, extractLength,
      reduceCtorEq, if_true, if_false] <;> bv_decide

private theorem aliasDecoded (tag : RegisterShiftOpcode) (raw : Slot) (ip : Word)
    (idx : BitVec 2) (length : rawAlias tag raw) :
    aliasFits tag (bitfieldFields (aliasTag tag) raw ip idx).imm := by
  have fields := aliasFields tag raw ip idx
  simp only [aliasFits, fields.1, fields.2]
  have fitNat : (raw.extractLsb' 27 6).toNat + 1 = 64 - (rawCount tag raw).toNat := length
  have pos := (rawCount tag raw).isLt
  have width := (raw.extractLsb' 27 6).isLt
  have countNat : ((rawCount tag raw).zeroExtend 64).toNat = (rawCount tag raw).toNat := by
    exact BitVec.toNat_setWidth' (by decide) _
  have lenNat : ((raw.extractLsb' 27 6).zeroExtend 64).toNat =
      (raw.extractLsb' 27 6).toNat := by
    exact BitVec.toNat_setWidth' (by decide) _
  have embedded : (rawCount tag raw).zeroExtend 64 ≤ 64#64 := by
    change ((rawCount tag raw).zeroExtend 64).toNat ≤ 64
    rw [countNat]
    omega
  apply BitVec.eq_of_toNat_eq
  rw [BitVec.toNat_sub_of_le embedded, BitVec.toNat_add, countNat, lenNat]
  change ((raw.extractLsb' 27 6).toNat + 1) % 2^64 = 64 - (rawCount tag raw).toNat
  omega

end IA64Alu.ShiftEffects

namespace IA64Alu.ShiftEffects
open FullDecodeSpec FullDecodeImplementation ValueEffects
open IA64GenericTail (Abi ExitOptions)
open I29Effects (executeChosen selectedIssue valuesOnly slotBefore slotAfter)

def aliasNaT (tag : RegisterShiftOpcode) (i : IA64Tcg.Slot) (v : Values) : Bool :=
  natBit v (if tag = .SHL then i.r2 else i.r3)

private theorem aliasBody (tag : RegisterShiftOpcode) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (v : Values) (range : aliasFits tag i.imm)
    (live : i.dst ≠ 0) (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v (bitfieldBodySpec (aliasTag tag) i o) = some next ∧
      visible next =
        (fun r => if r = i.dst then immediateResult tag i v else v (.gr r),
         fun r => if r = i.dst then aliasNaT tag i v else natBit v r) := by
  obtain ⟨stage, done, grs, packed⟩ := aliasValue tag o.valueCaps i v range
  have nats (r : AluGR) : natBit stage r = natBit v r := by
    simp only [natBit, bankArg, packed]
  have cached : soundFacts o.masksClear o.masksSet stage := by
    intro r
    exact (nats r).symm ▸ sound r
  let src := if tag = .SHL then i.r2 else i.r3
  obtain ⟨next, after, effect⟩ := unaryNaTCopy o.valueCaps o.masksDirty i.dst src i.r2
    stage o.masksClear o.masksSet live cached
  refine ⟨next, ?_, ?_⟩
  · unfold bitfieldBodySpec
    rw [if_neg live, sequence, done]
    cases tag <;> exact after
  · simp [effect, sdCopy, aliasNaT, src, grs, nats]

theorem aliasSlot (tag : RegisterShiftOpcode) (state : IA64Slot.State) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (o : AluSlotOptions) (v : Values)
    (sof : BitVec 8) (low high ip : Word) (index : BitVec 2)
    (defined : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (bitfieldFormat (aliasTag tag)) low high index)
    (length : rawAlias tag (slotBits low high index))
    (facts : predicateSound (bitfieldFields (aliasTag tag) (slotBits low high index) ip index).qp
      o.facts.predicate (ScalarEffects.qualifier v (bitfieldFields (aliasTag tag) (slotBits low high index) ip index)))
    (frameCache : o.facts.checkedSof ≤ sof.toNat)
    (nats : soundFacts o.masksClear o.masksSet v) :
    let d := bitfieldFields (aliasTag tag) (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cBitfieldSlot state opt (aliasTag tag) low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    ∃ pre body post : List PublishedAluOp,
      actual = some (pre ++ body ++ post) ∧
      pub (slotBefore d opt) = some pre ∧
      pub (normalIssueSpec opt d (bitfieldBodySpec (aliasTag tag) d opt)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      executeChosen v (selectedIssue d opt (ScalarEffects.qualifier v d) sof) (valuesOnly body) =
        some (NormalScalarEffects.reference (immediateResult tag) (aliasNaT tag) d v sof) := by
  let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
  have source := (publishedBitfield (aliasTag tag) state opt low high ip index host abi leave site).1 defined
  have sizes := aliasDecoded tag (slotBits low high index) ip index length
  exact NormalScalarEffects.normalSlotEffect state opt _ v sof (immediateResult tag) (aliasNaT tag) _
    (fun live => aliasBody tag opt _ v sizes live nats) facts frameCache abi leave site _ source.1 source.2

end IA64Alu.ShiftEffects

namespace IA64Alu.ShiftEffects
open FullDecodeSpec FullDecodeImplementation ValueEffects
open IA64GenericTail (Abi ExitOptions)
open I29Effects (executeChosen selectedIssue valuesOnly slotBefore slotAfter)

def RegisterContract (tag : RegisterShiftOpcode) : Prop :=
  ∀ (state : IA64Slot.State) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (o : AluSlotOptions) (v : Values)
    (sof : BitVec 8) (low high ip : Word) (index : BitVec 2),
    let d := registerShiftFields tag (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cRegisterShiftSlot state opt tag low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (registerShiftFormat tag) low high index →
    predicateSound (registerShiftFields tag (slotBits low high index) ip index).qp
      o.facts.predicate (ScalarEffects.qualifier v
        (registerShiftFields tag (slotBits low high index) ip index)) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    ∃ pre body post : List PublishedAluOp,
      actual = some (pre ++ body ++ post) ∧
      pub (slotBefore d opt) = some pre ∧
      pub (normalIssueSpec opt d (registerShiftBodySpec tag d opt)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      I29Effects.executeChosen v (selectedIssue d opt (ScalarEffects.qualifier v d) sof)
        (valuesOnly body) = some (NormalScalarEffects.reference (value tag) newNaT d v sof)

def AliasContract (tag : RegisterShiftOpcode) : Prop :=
  ∀ (state : IA64Slot.State) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (o : AluSlotOptions) (v : Values)
    (sof : BitVec 8) (low high ip : Word) (index : BitVec 2),
    let d := bitfieldFields (aliasTag tag) (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cBitfieldSlot state opt (aliasTag tag) low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (bitfieldFormat (aliasTag tag)) low high index →
    rawAlias tag (slotBits low high index) →
    predicateSound (bitfieldFields (aliasTag tag) (slotBits low high index) ip index).qp
      o.facts.predicate (ScalarEffects.qualifier v (bitfieldFields (aliasTag tag) (slotBits low high index) ip index)) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    ∃ pre body post : List PublishedAluOp,
      actual = some (pre ++ body ++ post) ∧
      pub (slotBefore d opt) = some pre ∧
      pub (normalIssueSpec opt d (bitfieldBodySpec (aliasTag tag) d opt)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      executeChosen v (selectedIssue d opt (ScalarEffects.qualifier v d) sof) (valuesOnly body) =
        some (NormalScalarEffects.reference (immediateResult tag) (aliasNaT tag) d v sof)

private def registerWitness (tag : RegisterShiftOpcode) : Word :=
  let cell : Word := match tag with
    | .SHL => 1#64 <<< 12#64
    | .SHRU => 0#64
    | .SHR => 2#64 <<< 10#64
  (7#64 <<< 19#64) ||| (1#64 <<< 18#64) ||| (1#64 <<< 15#64) ||| cell

private def aliasWitnessLow (tag : RegisterShiftOpcode) : Word :=
  (1#64 <<< 52#64) ||| (if tag = .SHR then 1#64 <<< 59#64 else 0#64)

private def aliasWitnessHigh (tag : RegisterShiftOpcode) : Word :=
  let dep : Word := if tag = .SHL then (1#64 <<< 15#64) ||| (63#64 <<< 2#64) else 0#64
  (5#64 <<< 19#64) ||| (1#64 <<< 16#64) ||| (63#64 <<< 9#64) ||| dep

private theorem shiftExamples (tag : RegisterShiftOpcode) :
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (registerShiftFormat tag)
      (1#64 <<< 52#64) (registerWitness tag) 1 ∧
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (bitfieldFormat (aliasTag tag))
      (aliasWitnessLow tag) (aliasWitnessHigh tag) 1 ∧
    rawAlias tag (slotBits (aliasWitnessLow tag) (aliasWitnessHigh tag) 1) := by
  cases tag <;> simp [aBundleEncoding, registerShiftFormat, bitfieldFormat, aliasTag, formUnit,
    aEncoding, iMajorSeven, iShiftCells, iCell, iBitfieldEncoding, slotBits, templateBits,
    validTemplate, templateUnit, registerWitness, aliasWitnessLow, aliasWitnessHigh, rawAlias, rawCount]

def Family (left : Bool) : Prop :=
  ∀ tag : RegisterShiftOpcode, (decide (tag = .SHL)) = left →
    (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (registerShiftFormat tag)
      (1#64 <<< 52#64) (registerWitness tag) 1) ∧
    (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (bitfieldFormat (aliasTag tag))
      (aliasWitnessLow tag) (aliasWitnessHigh tag) 1 ∧
      rawAlias tag (slotBits (aliasWitnessLow tag) (aliasWitnessHigh tag) 1)) ∧
    RegisterContract tag ∧ AliasContract tag

theorem bothForms (left : Bool) : Family left := by
  intro tag _
  exact ⟨(shiftExamples tag).1, (shiftExamples tag).2, registerSlot tag, aliasSlot tag⟩

theorem shlFamily : Family true := bothForms true
theorem shrFamily : Family false := bothForms false

end IA64Alu.ShiftEffects

namespace IA64Alu.ShiftCounts

theorem signField (bits len : Word) (atLeastOne : 1#64 ≤ len) (atMostWord : len ≤ 64#64) :
    let payload := bits &&& ((1#64 <<< len) - 1#64)
    let sign := 1#64 <<< (len - 1#64)
    (payload ^^^ sign) - sign =
      (bits <<< (64#64 - len)).sshiftRight' (64#64 - len) := by
  have count : len - 1#64 < 64#64 := by bv_decide
  obtain ⟨hi, lo, hiRange, loRange, split⟩ := lowSixCount (len - 1#64) count
  have eq : len = BitVec.ofNat 64 (hi * 8 + lo) + 1#64 := by
    rw [← split]
    have cancel (x : Word) : x - 1#64 + 1#64 = x := by bv_decide
    exact (cancel len).symm
  rw [eq]
  clear atLeastOne atMostWord count split eq
  rcases digitCases hi hiRange with h | h | h | h | h | h | h | h <;> subst hi <;>
    rcases digitCases lo loRange with l | l | l | l | l | l | l | l <;> subst lo <;> bv_decide

end IA64Alu.ShiftCounts

namespace IA64Alu.ShiftEffects
open FullDecodeSpec ValueEffects
open BooleanEffects (input temporaryRead)
open ArithmeticEffects (immediateAdd shiftRightValue)
open PointerEffects (temporaryOutput)

def extractTag (signed : Bool) : BitfieldOpcode := if signed then .EXTR else .EXTRU

-- SDM Vol. 3, p. 3:54. Length is capped at the end of the GR,
-- and the selected field is widened with zero or its own sign.
def extractResult (signed : Bool) (src pos len : Word) : Word :=
  let width := if 64#64 < pos + len then 64#64 - pos else len
  let right := src >>> pos
  if signed then (right <<< (64#64 - width)).sshiftRight' (64#64 - width)
  else right &&& ((1#64 <<< width) - 1#64)

private theorem extractEffective (pos len : Word) (p : pos < 64#64) (l : len ≤ 64#64) :
    fitField pos len = if 64#64 < pos + len then 64#64 - pos else len := by
  unfold fitField
  bv_decide

theorem extractValue (signed : Bool) (c : ValueCapabilities) (d : IA64Tcg.Slot)
    (v : Values) (nominal : 1#64 ≤ extractLength d.imm ∧ extractLength d.imm ≤ 64#64) :
    ∃ next, execute v (bitfieldValueSpec c (extractTag signed) (.gr d.dst)
      (grInput d.r2) (grInput d.r3) d.imm) = some next ∧
      (∀ q, next (.gr q) =
        if q = d.dst then extractResult signed (input v d.r3) (fieldPosition d.imm) (extractLength d.imm)
        else v (.gr q)) ∧
      (∀ row, next (.packedNaT row) = v (.packedNaT row)) := by
  let p := fieldPosition d.imm
  let n := extractLength d.imm
  have within := fieldUnder64 d.imm
  have effective := extractEffective p n within nominal.2
  have range : 1#64 ≤ fitField p n ∧ fitField p n ≤ 64#64 := by
    have bound (p n : Word) (hp : p < 64#64) (hn : 1#64 ≤ n ∧ n ≤ 64#64) :
        1#64 ≤ fitField p n ∧ fitField p n ≤ 64#64 := by
      unfold fitField
      bv_decide
    exact bound _ _ within nominal
  cases signed
  case false =>
    simp only [extractTag, Bool.false_eq_true, if_false, bitfieldValueSpec, if_true,
      genericConstant, genericImm, genericBinary, sequence]
    simp only [shiftRightValue _ _ _ _ _ (temporaryOutput 1), Option.bind_some]
    simp only [irValueSpec, moveSpec, reduceCtorEq, if_false, one, execute, operate, Option.bind,
      readConst, readTemporary, temporaryRead, extractResult, lowField]
    simp [write]
    intro q
    by_cases h : q = d.dst
    · simp only [h, if_true]
      simp [effective, p, n, BitVec.and_comm]
    · simp [h]
  case true =>
    simp only [extractTag, if_true, bitfieldValueSpec, genericConstant, genericImm, genericBinary,
      sequence, immediateAdd _ _ _ _ _ (temporaryOutput 1), Option.bind_some]
    simp only [irValueSpec, moveSpec, reduceCtorEq, if_false, one, execute, operate, Option.bind,
      readConst, readTemporary, temporaryRead, inputTemporary, extractResult, lowField, if_true]
    simp only [show (-1 : Word) = -(1#64) from rfl, BitVec.add_neg_eq_sub]
    simp [write]
    intro q
    by_cases h : q = d.dst
    · simp only [h, if_true]
      have actual := ShiftCounts.signField (input v d.r3 >>> p) (fitField p n) range.1 range.2
      rw [effective] at actual
      simpa [p, n, effective] using actual
    · simp [h]

end IA64Alu.ShiftEffects

namespace IA64Alu.ShiftEffects
open FullDecodeSpec FullDecodeImplementation ValueEffects
open IA64GenericTail (Abi ExitOptions)
open I29Effects (executeChosen selectedIssue valuesOnly slotBefore slotAfter)

def extrRef (signed : Bool) (i : IA64Tcg.Slot) (v : Values) : Word :=
  extractResult signed (BooleanEffects.input v i.r3) (fieldPosition i.imm) (extractLength i.imm)

def extrNaT (i : IA64Tcg.Slot) (v : Values) : Bool := natBit v i.r3

private theorem decodedLength (signed : Bool) (raw : Slot) (ip : Word) (index : BitVec 2) :
    let i := bitfieldFields (extractTag signed) raw ip index
    extractLength i.imm = (raw.extractLsb' 27 6).zeroExtend 64 + 1#64 := by
  cases signed <;>
    simp only [extractTag, Bool.false_eq_true, if_false, if_true, bitfieldFields, bitfieldFormat,
      emittedRecord, aRecord, aRecordTail, aImm, bitfieldImm, packBitfield, extractLength] <;> bv_decide

private theorem extrBody (signed : Bool) (o : AluSlotOptions) (i : IA64Tcg.Slot) (v : Values)
    (live : i.dst ≠ 0) (sound : soundFacts o.masksClear o.masksSet v)
    (range : 1#64 ≤ extractLength i.imm ∧ extractLength i.imm ≤ 64#64) :
    ∃ next, execute v (bitfieldBodySpec (extractTag signed) i o) = some next ∧
      visible next =
        (fun r => if r = i.dst then extrRef signed i v else v (.gr r),
         fun r => if r = i.dst then extrNaT i v else natBit v r) := by
  obtain ⟨stage, done, grs, packed⟩ := extractValue signed o.valueCaps i v range
  have nats (r : AluGR) : natBit stage r = natBit v r := by
    simp only [natBit, bankArg, packed]
  have cached : soundFacts o.masksClear o.masksSet stage := by
    intro r
    exact (nats r).symm ▸ sound r
  obtain ⟨next, after, effect⟩ := unaryNaTCopy o.valueCaps o.masksDirty i.dst i.r3 i.r2
    stage o.masksClear o.masksSet live cached
  refine ⟨next, ?_, ?_⟩
  · unfold bitfieldBodySpec
    rw [if_neg live, sequence, done]
    cases signed <;> exact after
  · simp [effect, sdCopy, extrNaT, extrRef, grs, nats]

def extrFamily : Prop :=
  (∀ signed : Bool, aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (bitfieldFormat (extractTag signed)) ((1#64 <<< 52#64) ||| (if signed then 1#64 <<< 59#64 else 0#64))
    ((5#64 <<< 19#64) ||| (1#64 <<< 16#64)) 1) ∧
  ∀ (signed : Bool) (state : IA64Slot.State) (host : IA64HelperEmitters.Host)
    (abi : Abi) (leave : ExitOptions) (site : Nat) (o : AluSlotOptions) (v : Values)
    (sof : BitVec 8) (low high ip : Word) (index : BitVec 2),
    let tag := extractTag signed
    let d := bitfieldFields tag (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cBitfieldSlot state opt tag low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (bitfieldFormat tag) low high index →
    predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    ∃ pre body post : List PublishedAluOp,
      actual = some (pre ++ body ++ post) ∧
      pub (slotBefore d opt) = some pre ∧
      pub (normalIssueSpec opt d (bitfieldBodySpec tag d opt)) = some body ∧
      pub (slotAfter state d opt) = some post ∧
      executeChosen v (selectedIssue d opt (ScalarEffects.qualifier v d) sof) (valuesOnly body) =
        some (NormalScalarEffects.reference (extrRef signed) extrNaT d v sof)

theorem extrComplete : extrFamily := by
  constructor
  · intro signed
    cases signed <;> simp [aBundleEncoding, bitfieldFormat, extractTag, formUnit, aEncoding,
      iBitfieldEncoding, slotBits, templateBits, validTemplate, templateUnit]
  · intro signed state host abi leave site o v sof low high ip index
    dsimp only
    intro defined facts frameCache nats
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    have source := (publishedBitfield (extractTag signed) state opt low high ip index host abi leave site).1 defined
    have range : 1#64 ≤ extractLength (bitfieldFields (extractTag signed)
          (slotBits low high index) ip index).imm ∧
        extractLength (bitfieldFields (extractTag signed) (slotBits low high index) ip index).imm ≤ 64#64 := by
      rw [decodedLength]
      have within (n : BitVec 6) : 1#64 ≤ n.zeroExtend 64 + 1#64 ∧
          n.zeroExtend 64 + 1#64 ≤ 64#64 := by bv_decide
      exact within _
    exact NormalScalarEffects.normalSlotEffect state opt _ v sof (extrRef signed) extrNaT _
      (fun live => extrBody signed opt _ v live nats range) facts frameCache abi leave site _ source.1 source.2

end IA64Alu.ShiftEffects
