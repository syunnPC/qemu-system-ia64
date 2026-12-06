/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Compare

open IA64Alu FullDecodeSpec FullDecodeImplementation

inductive TestOpcode where
  | TNAT_Z | TNAT_NZ | TF_Z | TF_NZ | TBIT_Z | TBIT_NZ
  deriving DecidableEq

def testFormat : TestOpcode → Form
  | .TNAT_Z => .iPredicate .i17 false
  | .TNAT_NZ => .iPredicate .i17 true
  | .TF_Z => .iPredicate .i30 false
  | .TF_NZ => .iPredicate .i30 true
  | .TBIT_Z => .iPredicate .i16 false
  | .TBIT_NZ => .iPredicate .i16 true

def testDecode : TestOpcode → Word → Word → Word → BitVec 2 → Observation
  | .TNAT_Z => bundleTNAT_Z
  | .TNAT_NZ => bundleTNAT_NZ
  | .TF_Z => bundleTF_Z
  | .TF_NZ => bundleTF_NZ
  | .TBIT_Z => bundleTBIT_Z
  | .TBIT_NZ => bundleTBIT_NZ

private theorem testDecode_complete (op : TestOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (testFormat op) (testDecode op) := by
  cases op
  · exact TNAT_Z_complete
  · exact TNAT_NZ_complete
  · exact TF_Z_complete
  · exact TF_NZ_complete
  · exact TBIT_Z_complete
  · exact TBIT_NZ_complete

private def testUpdate (bits : BitVec 2) : Update :=
  if bits = 0 then .complement
  else if bits = 1 then .andBoth
  else if bits = 2 then .orBoth
  else .orAndComplement

private def boolWord (bit : Bool) : ValueArgument :=
  .constant (if bit then 1 else 0)

private def cTestWrite (mode : Update) (p q : Predicate) (yes no : ValueArgument) : List Operation :=
  match mode with
  | .complement => targetMov p yes ++ targetMov q no
  | .andBoth => [.branch true yes .testDone] ++ clears p q ++ [.label .testDone]
  | .orBoth => [.branch false yes .testDone] ++
      targetMov p (.constant 1) ++ targetMov q (.constant 1) ++ [.label .testDone]
  | .orAndComplement => [.branch false yes .testDone] ++
      targetMov p (.constant 1) ++ targetMov q (.constant 0) ++ [.label .testDone]

private def expectedTestWrite (mode : Update) (i : Operands) (test invert : ValueArgument) :
    List Operation :=
  let (skip, first, second) := match mode with
    | .complement => (none, test, invert)
    | .andBoth => (some true, .constant 0, .constant 0)
    | .orBoth => (some false, .constant 1, .constant 1)
    | .orAndComplement => (some false, .constant 1, .constant 0)
  let writes := targetMov i.firstPredicate first ++ targetMov i.secondPredicate second
  match skip with
  | none => writes
  | some nonzero => .branch nonzero test .testDone :: (writes ++ [.label .testDone])

private theorem testWrites_match (mode : Update) (i : Operands) (yes no : ValueArgument) :
    cTestWrite mode i.firstPredicate i.secondPredicate yes no = expectedTestWrite mode i yes no := by
  cases mode <;> simp [cTestWrite, expectedTestWrite, clears, List.append_assoc]

private def isNonzero : TestOpcode → Bool
  | .TNAT_NZ | .TF_NZ | .TBIT_NZ => true
  | _ => false

private def isFeature : TestOpcode → Bool
  | .TF_Z | .TF_NZ => true
  | _ => false

private def isBit : TestOpcode → Bool
  | .TBIT_Z | .TBIT_NZ => true
  | _ => false

private def bitTestCompute (native : Bool) (o : Context) (nz : Bool) (i : Operands) (mode : Update) :
    List Operation :=
  let bit := ValueArgument.temporary 0
  let cond := ValueArgument.temporary 1
  let opposite := ValueArgument.temporary 2
  let input := grInput i.second
  let shift := if native then i.immediate &&& 63#64 else fieldPosition i.immediate
  let emit := if native then cIrValue o.caps else irValueSpec o.caps
  let commit := if native then cTestWrite mode i.firstPredicate i.secondPredicate
    else expectedTestWrite mode i
  [move bit input] ++ (emit (.shri, [bit, bit, .immediate shift])).map .value ++
    (emit (.andi, [bit, bit, .immediate 1])).map .value ++
    [if nz then move cond bit else bitwise .xor cond bit (.constant 1),
      bitwise .xor opposite cond (.constant 1)] ++ commit cond opposite

private theorem bitTestCompute_matches (o : Context) (nz : Bool) (i : Operands) (mode : Update) :
    bitTestCompute true o nz i mode = bitTestCompute false o nz i mode := by
  simp only [bitTestCompute, if_true, Bool.false_eq_true, if_false, fieldPosition_matches,
    irValue_match, testWrites_match]

private def bitTestBody (native : Bool) (o : Context) (nz : Bool) (i : Operands) (mode : Update) :
    List Operation :=
  let readFact := if native then cPackedNaTFact else packedNaTFactSpec
  let fact := readFact o.knownClear o.knownSet i.second
  let route := if native then cNaTRoute else expectedNaT
  let compute := bitTestCompute native o nz i mode
  match route mode i.firstPredicate i.secondPredicate .clear fact with
  | .normal => compute
  | .knownNaT clears => clears
  | .check _ _ branch =>
    let (read, bit) := compareRead native o i.second 0
    read ++ branch bit ++ compute ++ [.label .done]

private theorem bitTestBody_matches (o : Context) (nz : Bool) (i : Operands) (mode : Update) :
    bitTestBody true o nz i mode = bitTestBody false o nz i mode := by
  simp only [bitTestBody, if_true, Bool.false_eq_true, if_false, packedNaTFact_match, compareNaT_matches]
  split <;> simp only [compareRead_matches, bitTestCompute_matches]

private def cTestBody (o : Context) (op : TestOpcode) (i : Operands) (bits : BitVec 2)
    (features : Word) : List Operation :=
  let nz := isNonzero op
  let write := cTestWrite (testUpdate bits) i.firstPredicate i.secondPredicate
  if isBit op then bitTestBody true o nz i (testUpdate bits)
  else if isFeature op then
    let bit := ((features >>> i.immediate) &&& 1#64) != 0#64
    let cond := if nz then bit else !bit
    write (boolWord cond) (boolWord (!cond))
  else
    let fact := cPackedNaTFact o.knownClear o.knownSet i.second
    if fact == .clear || fact == .set then
      let cond := if nz then fact == .set else fact == .clear
      write (boolWord cond) (boolWord (!cond))
    else
      let (read, source) := compareRead true o i.second 0
      let cond := ValueArgument.temporary 0
      let complement := ValueArgument.temporary 1
      let test := if nz then move cond source else bitwise .xor cond source (.constant 1)
      read ++ [test, bitwise .xor complement cond (.constant 1)] ++ write cond complement

private def expectedTestBody (o : Context) (op : TestOpcode) (i : Operands)
    (bits : BitVec 2) (features : Word) : List Operation :=
  let write := expectedTestWrite (testUpdate bits) i
  let nz := isNonzero op
  if isBit op then bitTestBody false o nz i (testUpdate bits)
  else if isFeature op then
    let yes := features.getLsbD i.immediate.toNat == nz
    write (boolWord yes) (boolWord (!yes))
  else
    match packedNaTFactSpec o.knownClear o.knownSet i.second with
    | .clear => write (boolWord (!nz)) (boolWord nz)
    | .set => write (boolWord nz) (boolWord (!nz))
    | .unknown =>
      let (load, nat) := compareRead false o i.second 0
      let yes := ValueArgument.temporary 0
      let no := ValueArgument.temporary 1
      let conversion := if nz then move yes nat else bitwise .xor yes nat (.constant 1)
      load ++ [conversion, bitwise .xor no yes (.constant 1)] ++ write yes no

private theorem featureBit_matches (features index : Word) :
    (((features >>> index) &&& 1#64) != 0#64) = features.getLsbD index.toNat := by
  have low (x : Word) : ((x &&& 1#64) != 0#64) = x.getLsbD 0 := by bv_decide
  rw [low]
  change (features >>> index.toNat).getLsbD 0 = features.getLsbD index.toNat
  simp

private theorem testBody_match (o : Context) (op : TestOpcode) (i : Operands)
    (bits : BitVec 2) (features : Word) :
    cTestBody o op i bits features = expectedTestBody o op i bits features := by
  have step := testWrites_match (testUpdate bits) i
  cases op <;> simp only [cTestBody, expectedTestBody, isNonzero, isFeature, isBit, step, packedNaTFact_match, bitTestBody_matches,
    compareRead_matches, featureBit_matches, Bool.false_eq_true, if_false, if_true]
  all_goals first
    | cases packedNaTFactSpec o.knownClear o.knownSet i.second <;> rfl
    | cases features.getLsbD i.immediate.toNat <;> rfl

def cTestBundle (s : IA64Slot.State) (o : AluSlotOptions) (features : Word) (op : TestOpcode)
    (low high ip : Word) (index : BitVec 2) : Option (List SlotOp) :=
  let wire := testDecode op low high ip index
  if wire.getLsbD 394 then
    let input := inputFromWire wire
    let ctx : Context := ⟨o.valueCaps, fun _ => false, o.masksClear, o.masksSet⟩
    some (cPredicateSlot s o input (cTestBody ctx op input.data (wire.extractLsb' 18 2) features))
  else none

def expectedTestBundle (s : IA64Slot.State) (o : AluSlotOptions) (features : Word) (op : TestOpcode)
    (low high ip : Word) (index : BitVec 2) : Option (List SlotOp) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (testFormat op) low high ip index
  if wire.getLsbD 394 then
    let input := inputFromWire wire
    let ctx : Context := ⟨o.valueCaps, fun _ => false, o.masksClear, o.masksSet⟩
    some (expectedPredicateSlot s o input (expectedTestBody ctx op input.data (wire.extractLsb' 18 2) features))
  else none

theorem testPublication (op : TestOpcode) (s : IA64Slot.State) (o : AluSlotOptions)
    (features low high ip : Word) (index : BitVec 2) (host : IA64HelperEmitters.Host)
    (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions) (site : Nat) :
    let actual := (cTestBundle s o features op low high ip index).bind (publish (sourceTail host abi) o exit site)
    let expected := (expectedTestBundle s o features op low high ip index).bind (publish (expectedTail abi) o exit site)
    actual = expected ∧
      (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (testFormat op) low high index →
        actual.isSome = true) := by
  have raw :
      cTestBundle s o features op low high ip index = expectedTestBundle s o features op low high ip index := by
    simp only [cTestBundle, expectedTestBundle, (testDecode_complete op low high ip index).1,
      testBody_match, predicateSlot_matches]
  dsimp only
  rw [raw, sourceTail_matches]
  refine ⟨rfl, ?_⟩
  intro assigned
  have present := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (testFormat op) low high ip index).mpr assigned
  simp only [expectedTestBundle, present, if_true]
  exact predicateSlotPublishes _ _ _ _ _ _ _

end IA64Compare
