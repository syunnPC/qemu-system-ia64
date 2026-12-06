/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpBitwise

def cCompute (route : Group × Nat) (out left right : Value) : List Primitive :=
  match route with
  | (.logical, mode) =>
    match mode with
    | 0 => [.band out left right]
    | 1 => [.andc out left right]
    | 2 => [.or out left right]
    | _ => [.xor out left right]
  | (.swap, form) =>
    [.shri out left 32, .depositHigh32 out out right] ++
      (if form ≠ 0 then [.xori out out (1#64 <<< (if form = 1 then 63 else 31))] else [])
  | (.mix, form) =>
    [if form = 2 then .shri out right 32 else .unsigned32 out right] ++
      (if form = 1 then [.depositHigh32 out out left]
       else [.andi left left 0xffffffff00000000, .or out out left])
  | (.extend, form) =>
    (if form = 1 then [.shri out right 32, .signShift left left 63]
     else [.unsigned32 out right, .signExtract31 left left]) ++
      [.depositHigh32 out out left]
  | (.scalarMerge, _) | (.packedCopy, _) => []
  | (.parallelMerge, form) =>
    let mask := if form = 2 then 0xff800000ff800000 else 0x8000000080000000
    [.andi out left mask] ++ (if form = 0 then [.xori out out mask] else []) ++
      [.andi right right (~~~mask), .or out out right]

def expectedCompute (op : Opcode) (out left right : Value) : List Primitive :=
  match op with
  | .FMERGE | .FMERGE_S | .FMERGE_SE | .FPABS | .FPNEG | .FPNEGABS => []
  | .FAND => [.band out left right]
  | .FANDCM => [.andc out left right]
  | .FOR => [.or out left right]
  | .FXOR => [.xor out left right]
  | .FSWAP => [.shri out left 32, .depositHigh32 out out right]
  | .FSWAP_NL => [.shri out left 32, .depositHigh32 out out right, .xori out out 0x8000000000000000]
  | .FSWAP_NR => [.shri out left 32, .depositHigh32 out out right, .xori out out 0x80000000]
  | .FMIX_LR => [.unsigned32 out right, .andi left left 0xffffffff00000000, .or out out left]
  | .FMIX_R => [.unsigned32 out right, .depositHigh32 out out left]
  | .FMIX_L => [.shri out right 32, .andi left left 0xffffffff00000000, .or out out left]
  | .FSXT_R => [.unsigned32 out right, .signExtract31 left left, .depositHigh32 out out left]
  | .FSXT_L => [.shri out right 32, .signShift left left 63, .depositHigh32 out out left]
  | .FPMERGE =>
    [.andi out left 0x8000000080000000, .xori out out 0x8000000080000000,
      .andi right right 0x7fffffff7fffffff, .or out out right]
  | .FPMERGE_S =>
    [.andi out left 0x8000000080000000, .andi right right 0x7fffffff7fffffff, .or out out right]
  | .FPMERGE_SE =>
    [.andi out left 0xff800000ff800000, .andi right right 0x007fffff007fffff, .or out out right]

theorem compute_matches (op : Opcode) (out left right : Value) :
    cCompute (sourceDispatch op) out left right = expectedCompute op out left right := by
  rw [dispatch_matches]
  cases op <;> rfl

end IA64FpBitwise
/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpBitwise

structure Sources where
  destination : Register
  first : Register
  second : Register
  deriving DecidableEq

inductive Fallback where
  | flogical_and | flogical_andcm | flogical_or | flogical_xor
  | fswap | fmix | fsxt | fpmerge | fmerge_ns | fmerge_s | fmerge_se | fpabs | fpneg | fpnegabs
  deriving DecidableEq

inductive Step where
  | value (operation : Primitive)
  | branchSlow (test : Value)
  | branchSlowEq (test : Value) (matchValue : Word)
  | jumpDone
  | slow
  | fallback (helper : Fallback) (source : Sources) (form : BitVec 32)
  | done
  deriving DecidableEq

def cFallback (route : Group × Nat) (i : Sources) : Step :=
  match route with
  | (.logical, mode) =>
    let helper : Fallback := match mode with
      | 0 => .flogical_and
      | 1 => .flogical_andcm
      | 2 => .flogical_or
      | _ => .flogical_xor
    .fallback helper i 0
  | (.swap, form) => .fallback .fswap i (BitVec.ofNat 32 form)
  | (.mix, form) => .fallback .fmix i (BitVec.ofNat 32 form)
  | (.extend, form) => .fallback .fsxt i (BitVec.ofNat 32 form)
  | (.parallelMerge, form) => .fallback .fpmerge i (BitVec.ofNat 32 form)
  | (.scalarMerge, form) => .fallback
      (if form = 0 then .fmerge_ns else if form = 1 then .fmerge_s else .fmerge_se) i 0
  | (.packedCopy, mode) => .fallback
      (if mode = 1 then .fpabs else if mode = 2 then .fpneg else .fpnegabs) i 0

def expectedFallback (op : Opcode) (i : Sources) : Step :=
  match op with
  | .FPABS => .fallback .fpabs i 0
  | .FPNEG => .fallback .fpneg i 0
  | .FPNEGABS => .fallback .fpnegabs i 0
  | .FMERGE => .fallback .fmerge_ns i 0
  | .FMERGE_S => .fallback .fmerge_s i 0
  | .FMERGE_SE => .fallback .fmerge_se i 0
  | .FAND => .fallback .flogical_and i 0
  | .FANDCM => .fallback .flogical_andcm i 0
  | .FOR => .fallback .flogical_or i 0
  | .FXOR => .fallback .flogical_xor i 0
  | .FSWAP => .fallback .fswap i 0
  | .FSWAP_NL => .fallback .fswap i 1
  | .FSWAP_NR => .fallback .fswap i 2
  | .FMIX_LR => .fallback .fmix i 0
  | .FMIX_R => .fallback .fmix i 1
  | .FMIX_L => .fallback .fmix i 2
  | .FSXT_R => .fallback .fsxt i 0
  | .FSXT_L => .fallback .fsxt i 1
  | .FPMERGE => .fallback .fpmerge i 0
  | .FPMERGE_S => .fallback .fpmerge i 1
  | .FPMERGE_SE => .fallback .fpmerge i 2

theorem fallback_matches (op : Opcode) (i : Sources) :
    cFallback (sourceDispatch op) i = expectedFallback op i := by
  rw [dispatch_matches]
  cases op <;> rfl

-- The C function arguments may be evaluated in either order. Both
-- reads have separate temporaries even if the source FR numbers alias.
private def cPacket (cache : Cache) (i : Sources) (reverse : Bool) :
    List Step × Value × Value :=
  let (prep1, tag1) := cSpecial cache i.first 1
  let (prep2, tag2) := cSpecial cache i.second 3
  let special := Value.scratch 5
  let prep := if reverse then prep2 ++ prep1 else prep1 ++ prep2
  let (left, a) := cReadSignificand cache i.first 6
  let (right, b) := if i.first = i.second then ([], a) else cReadSignificand cache i.second 9
  ((prep ++ [Primitive.or special tag1 tag2]).map Step.value ++ [.branchSlow special] ++
     (left ++ right).map Step.value, a, b)

private def referencePacket (cache : Cache) (i : Sources) (reverse : Bool) :
    List Step × Value × Value :=
  let (prep1, a) := expectedSpecial cache i.first 1
  let (prep2, b) := expectedSpecial cache i.second 3
  let special := Value.scratch 5
  let (left, first) := expectedReadSignificand cache i.first 6
  let (right, second) := expectedReadSignificand cache i.second 9
  let operands := if i.first = i.second then ([], first) else (right, second)
  let read := if reverse then prep2 ++ prep1 else prep1 ++ prep2
  (read.map Step.value ++ [.value (.or special a b), .branchSlow special] ++
     left.map Step.value ++ operands.1.map Step.value, first, operands.2)

private theorem inputPaths_match (cache : Cache) (i : Sources) (reverse : Bool) :
    cPacket cache i reverse = referencePacket cache i reverse := by
  simp only [cPacket, referencePacket, special_matches, readSignificand_matches, List.map_append,
    List.append_assoc, List.map_cons, List.map_nil]
  by_cases same : i.first = i.second <;> simp [same]



private def binarySrc (r : Register) : Value :=
  if r = 0 then .literal 0 else if r = 1 then .literal 0x3ff0000000000000 else .register r

private def cBinarySpecial (cache : Cache) (r : Register) (site : Nat) : List Primitive × Value :=
  if r ≤ 1 then ([], .literal 0)
  else if cache.format r != .unknown then
    ([], .literal (if cache.format r != .binary then 1 else 0))
  else
    let word := (cBitLocation r).1
    let bit := (cBitLocation r).2
    let t := Value.scratch site
    ([.or t (.tag .nat word) (.tag .sig word), .or t t (.tag .extended word),
      .or t t (.tag .integerOrigin word), .shri t t bit, .andi t t 1], t)

private def expectedBinarySpecial (cache : Cache) (r : Register) (site : Nat) : List Primitive × Value :=
  if r = 0 ∨ r = 1 then ([], .literal 0)
  else match cache.format r with
    | .binary => ([], .literal 0)
    | .nat | .significand => ([], .literal 1)
    | .unknown =>
      let (row, bit) := referenceBitLocation r
      let t := Value.scratch site
      ([.or t (.tag .nat row) (.tag .sig row), .or t t (.tag .extended row),
        .or t t (.tag .integerOrigin row), .shri t t bit, .andi t t 1], t)

private theorem binarySpecial_matches (cache : Cache) (r : Register) (site : Nat) :
    cBinarySpecial cache r site = expectedBinarySpecial cache r site := by
  simp only [cBinarySpecial, expectedBinarySpecial, fixedRegister, location_matches]
  split
  · rfl
  · cases cache.format r <;> rfl

private def noNormalZero (r : Register) (site : Nat) : List Step :=
  if r = 1 then [] else
    let exp := Value.scratch site
    [.value (.andi exp (binarySrc r) 0x7ff0000000000000),
      .branchSlowEq exp 0, .branchSlowEq exp 0x7ff0000000000000]

private def cGuard (cache : Cache) (i : Sources) (form : Nat) (reverse : Bool) : List Step :=
  if i.first > 1 ∨ i.second > 1 then
    let (read, special) :=
      if i.first ≤ 1 then cBinarySpecial cache i.second 2
      else if i.second ≤ 1 then cBinarySpecial cache i.first 1
      else
        let (left, a) := cBinarySpecial cache i.first 1
        let (right, b) := cBinarySpecial cache i.second 2
        let combined := Value.scratch 3
        ((if reverse then right ++ left else left ++ right) ++ [Primitive.or combined a b], combined)
    read.map .value ++ [.branchSlow special] ++
      if form = 2 then noNormalZero i.first 12 ++ noNormalZero i.second 13
      else []
  else []

private def expectedGuard (cache : Cache) (i : Sources) (form : Nat) (reverse : Bool) : List Step :=
  if (i.first = 0 ∨ i.first = 1) ∧ (i.second = 0 ∨ i.second = 1) then []
  else
    let (read, special) :=
      if i.first = 0 ∨ i.first = 1 then expectedBinarySpecial cache i.second 2
      else if i.second = 0 ∨ i.second = 1 then expectedBinarySpecial cache i.first 1
      else
        let (left, a) := expectedBinarySpecial cache i.first 1
        let (right, b) := expectedBinarySpecial cache i.second 2
        let combined := Value.scratch 3
        ((if reverse then right ++ left else left ++ right) ++ [Primitive.or combined a b], combined)
    read.map .value ++ [.branchSlow special] ++
      if form = 2 then noNormalZero i.first 12 ++ noNormalZero i.second 13
      else []

private theorem guard_matches (cache : Cache) (i : Sources) (form : Nat) (reverse : Bool) :
    cGuard cache i form reverse = expectedGuard cache i form reverse := by
  have active : i.first > 1 ∨ i.second > 1 ↔ ¬(i.first ≤ 1 ∧ i.second ≤ 1) := by
    generalize i.first = a
    generalize i.second = b
    bv_decide
  simp only [cGuard, expectedGuard, active, fixedRegister, binarySpecial_matches]
  by_cases both : (i.first = 0 ∨ i.first = 1) ∧ (i.second = 0 ∨ i.second = 1)
  · rw [if_neg (fun contrary => contrary both), if_pos both]
  · rw [if_pos both, if_neg both]

private def cMergeCompute (i : Sources) (form : Nat) : List Primitive :=
  let left := Value.scratch 4
  let right := Value.scratch 5
  let out := Value.scratch 6
  let mask := if form = 2 then 0xfff0000000000000 else 0x8000000000000000
  (if form = 0 then [.bnot left (binarySrc i.first), .andi left left mask]
   else [.andi left (binarySrc i.first) mask]) ++
      [.andi right (binarySrc i.second) (~~~mask), .or out left right]

private def expectedMergeCompute (i : Sources) (form : Nat) : List Primitive :=
  let a := binarySrc i.first
  let b := binarySrc i.second
  let hi := Value.scratch 4
  let lo := Value.scratch 5
  let out := Value.scratch 6
  if form = 2 then
    [.andi hi a 0xfff0000000000000, .andi lo b 0x000fffffffffffff, .or out hi lo]
  else
    (if form = 0 then [.bnot hi a, .andi hi hi 0x8000000000000000]
     else [.andi hi a 0x8000000000000000]) ++
      [.andi lo b 0x7fffffffffffffff, .or out hi lo]

private theorem computeMerge_matches (i : Sources) (form : Nat) :
    cMergeCompute i form = expectedMergeCompute i form := by
  by_cases exp : form = 2
  · subst form
    rfl
  · simp only [cMergeCompute, expectedMergeCompute, exp, if_false]
    split <;> rfl

private def cBinaryWrite (cache : Cache) (r : Register) (value : Value) : List Primitive :=
  if r ≤ 1 then []
  else
    let (word, bit) := cBitLocation r
    let mask := ~~~(1#64 <<< BitVec.ofNat 64 bit)
    let clear (tag : PackedTag) := Primitive.andi (.tag tag word) (.tag tag word) mask
    [.move (.register r) value, clear .nat, clear .sig, clear .integerOrigin, clear .extended] ++
      cMarkWritten cache r

private def expectedBinaryWrite (cache : Cache) (r : Register) (value : Value) : List Primitive :=
  if r = 0 ∨ r = 1 then []
  else
    let (row, bit) := referenceBitLocation r
    let keep := ~~~(1#64 <<< BitVec.ofNat 64 bit)
    .move (.register r) value ::
      ([PackedTag.nat, .sig, .integerOrigin, .extended].map
       (fun tag => .andi (.tag tag row) (.tag tag row) keep) ++ expectedMarkWritten cache r)

private theorem binaryWrite_matches (cache : Cache) (r : Register) (value : Value) :
    cBinaryWrite cache r value = expectedBinaryWrite cache r value := by
  simp only [cBinaryWrite, expectedBinaryWrite, fixedRegister, location_matches, markWritten_matches]
  split <;> rfl

private def cMergeBody (cache : Cache) (i : Sources) (form : Nat) (reverse : Bool) : List Step :=
  let fallback := cFallback (.scalarMerge, form) i
  if i.destination ≤ 1 then []
  else if form = 2 ∧ (i.first = 0 ∨ i.second = 0) then [fallback]
  else
    cGuard cache i form reverse ++ (cMergeCompute i form ++ cBinaryWrite cache i.destination (.scratch 6)).map .value ++
      (if i.first ≤ 1 ∧ i.second ≤ 1 then [] else [.jumpDone, .slow, fallback, .done])

private def mergeForm : Opcode → Nat
  | .FMERGE => 0
  | .FMERGE_S => 1
  | .FMERGE_SE => 2
  | _ => 0

private def expectedMergeBody (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) : List Step :=
  let form := mergeForm op
  let fallback := expectedFallback op i
  if i.destination = 0 ∨ i.destination = 1 then []
  else if form = 2 ∧ (i.first = 0 ∨ i.second = 0) then [fallback]
  else
    expectedGuard cache i form reverse ++ (expectedMergeCompute i form).map .value ++
    (expectedBinaryWrite cache i.destination (.scratch 6)).map .value ++
      (if (i.first = 0 ∨ i.first = 1) ∧ (i.second = 0 ∨ i.second = 1) then []
       else [.jumpDone, .slow, fallback, .done])

theorem sourceMerge_matches (op : Opcode) (cache : Cache) (i : Sources) (reverse : Bool)
    (selected : (sourceDispatch op).1 = .scalarMerge) :
    cMergeBody cache i (sourceDispatch op).2 reverse = expectedMergeBody cache op i reverse := by
  have mode : (sourceDispatch op).2 = mergeForm op := by cases op <;> simp_all [sourceDispatch, mergeForm]
  have fallback : cFallback (.scalarMerge, mergeForm op) i = expectedFallback op i := by
    rw [← mode]
    have tag : (.scalarMerge, (sourceDispatch op).2) = sourceDispatch op := by
      exact Prod.ext selected.symm rfl
    exact tag ▸ fallback_matches op i
  simp only [cMergeBody, expectedMergeBody, fallback, mode, guard_matches, computeMerge_matches,
    binaryWrite_matches, fixedRegister, List.map_append, List.append_assoc]


private def cSignificandBody (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) : List Step :=
  if i.destination ≤ 1 then []
  else
    let (pre, left, right) := cPacket cache i reverse
    let out := Value.scratch 0
    pre ++ (cCompute (sourceDispatch op) out left right ++
      cWriteSignificand cache i.destination out).map Step.value ++
      [.jumpDone, .slow, cFallback (sourceDispatch op) i, .done]

private def expectedSignificandBody (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) : List Step :=
  if i.destination = 0 ∨ i.destination = 1 then []
  else
    let (head, first, second) := referencePacket cache i reverse
    let written := Value.scratch 0
    head ++ (expectedCompute op written first second).map Step.value ++
      (expectedWriteSignificand cache i.destination written).map Step.value ++
      [.jumpDone, .slow, expectedFallback op i, .done]

private theorem significandBody_matches (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) :
    cSignificandBody cache op i reverse = expectedSignificandBody cache op i reverse := by
  simp only [cSignificandBody, expectedSignificandBody, fixedRegister, inputPaths_match, compute_matches,
    writeSignificand_matches, fallback_matches, List.map_append, List.append_assoc]



private def cCopySignificand (r : Register) : List Primitive :=
  let dst := Value.scratch 6
  let exp := Value.scratch 7
  if r ≤ 1 then [.move dst (.literal (if r = 1 then 1#64 <<< 63#64 else 0))]
  else [.andi dst (binarySrc r) 0x000fffffffffffff, .shli dst dst 11,
        .andi exp (binarySrc r) 0x7ff0000000000000, .isNonzero exp exp,
        .shli exp exp 63, .or dst dst exp]

private def expectedCopySignificand (r : Register) : List Primitive :=
  let significand := Value.scratch 6
  let integerBit := Value.scratch 7
  if r = 0 ∨ r = 1 then [.move significand (.literal (if r = 0 then 0 else 0x8000000000000000))]
  else [.andi significand (.register r) ((1#64 <<< 52#64) - 1), .shli significand significand 11,
    .andi integerBit (.register r) (((1#64 <<< 11#64) - 1) <<< 52#64),
    .isNonzero integerBit integerBit, .shli integerBit integerBit 63, .or significand significand integerBit]

private theorem copySignificand_matches (r : Register) :
    cCopySignificand r = expectedCopySignificand r := by
  simp only [cCopySignificand, expectedCopySignificand, fixedRegister]
  split
  · rename_i fixed
    rcases fixed with zero | one
    · subst r; rfl
    · subst r; rfl
  · rename_i live
    have nz : r ≠ 0 := fun h => live (.inl h)
    have n1 : r ≠ 1 := fun h => live (.inr h)
    simp only [binarySrc, if_neg nz, if_neg n1]
    rfl

private def cPackedSign (mode : Nat) : Primitive :=
  let dst := Value.scratch 6
  if mode = 1 then .andi dst dst 0x7fffffff7fffffff
  else if mode = 2 then .xori dst dst 0x8000000080000000
  else .ori dst dst 0x8000000080000000

private def expectedPackedSign (op : Opcode) : Primitive :=
  let value := Value.scratch 6
  let signs : Word := (1#64 <<< 63#64) ||| (1#64 <<< 31#64)
  match op with
  | .FPABS => .andi value value (~~~signs)
  | .FPNEG => .xori value value signs
  | _ => .ori value value signs

private def cCopyBody (cache : Cache) (i : Sources) (mode : Nat) : List Step :=
  if i.destination ≤ 1 then []
  else
    let direct := (cCopySignificand i.first ++ [cPackedSign mode] ++
      cWriteSignificand cache i.destination (.scratch 6)).map Step.value
    if i.first ≤ 1 then direct
    else
      let (probe, special) := cBinarySpecial cache i.first 1
      probe.map Step.value ++ [.branchSlow special] ++ direct ++
        [.jumpDone, .slow, cFallback (.packedCopy, mode) i, .done]

private def expectedCopyBody (cache : Cache) (op : Opcode) (i : Sources) : List Step :=
  if i.destination = 0 ∨ i.destination = 1 then []
  else
    let value := expectedCopySignificand i.first ++ [expectedPackedSign op]
    let ops := (value ++ expectedWriteSignificand cache i.destination (.scratch 6)).map Step.value
    if i.first = 0 ∨ i.first = 1 then ops
    else
      let (read, condition) := expectedBinarySpecial cache i.first 1
      read.map Step.value ++ [.branchSlow condition] ++ ops ++
        [.jumpDone, .slow, expectedFallback op i, .done]

private theorem sourceCopy_matches (op : Opcode) (cache : Cache) (i : Sources)
    (selected : (sourceDispatch op).1 = .packedCopy) :
    cCopyBody cache i (sourceDispatch op).2 = expectedCopyBody cache op i := by
  have mode : cPackedSign (sourceDispatch op).2 = expectedPackedSign op := by
    cases op <;> first | rfl | contradiction
  have fallback : cFallback (.packedCopy, (sourceDispatch op).2) i = expectedFallback op i := by
    have tag : (.packedCopy, (sourceDispatch op).2) = sourceDispatch op := Prod.ext selected.symm rfl
    exact tag ▸ fallback_matches op i
  simp only [cCopyBody, expectedCopyBody, copySignificand_matches, writeSignificand_matches,
    binarySpecial_matches, fixedRegister, mode, fallback]


def cBody (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) : List Step :=
  if (sourceDispatch op).1 = .scalarMerge then cMergeBody cache i (sourceDispatch op).2 reverse
  else if (sourceDispatch op).1 = .packedCopy then cCopyBody cache i (sourceDispatch op).2
  else cSignificandBody cache op i reverse

def expectedBody (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) : List Step :=
  if (encodingDispatch op).1 = .scalarMerge then expectedMergeBody cache op i reverse
  else if (encodingDispatch op).1 = .packedCopy then expectedCopyBody cache op i
  else expectedSignificandBody cache op i reverse

theorem body_matches (cache : Cache) (op : Opcode) (i : Sources) (reverse : Bool) :
    cBody cache op i reverse = expectedBody cache op i reverse := by
  unfold cBody expectedBody
  rw [← dispatch_matches op]
  split
  · exact sourceMerge_matches op cache i reverse ‹_›
  · split
    · exact sourceCopy_matches op cache i ‹_›
    · exact significandBody_matches cache op i reverse

end IA64FpBitwise
