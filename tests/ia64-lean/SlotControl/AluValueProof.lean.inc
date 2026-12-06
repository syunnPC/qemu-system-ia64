/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

theorem ordinaryValueOps_match (tag : Opcode) : cOrdinaryValueOps tag = ordinaryValueSpec tag := by
  cases tag <;> rfl

theorem fastValueOps_match (tag : Opcode) : cFastValueOps tag = fastValueSpec tag := by
  cases tag <;> rfl

private def grInput (r : IA64Tcg.Reg) : ValueArgument :=
  if r = 0 then .constant 0 else .gr r

def bindValueOp (i : IA64Tcg.Slot) (op : ValueInsn) : ValueOp × List ValueArgument :=
  let bind : ValueOperand → ValueArgument
    | .dst => .gr i.dst
    | .left => grInput i.r2
    | .right => grInput i.r3
    | .pred => .pr i.qp
    | .imm => .immediate i.imm
    | .constImm => .constant i.imm
    | .constZero => .constant 0
    | .literal n => .immediate (BitVec.ofNat 64 n)
    | .temp n => .temporary n
  (op.opcode, op.operands.map bind)

open FullDecodeImplementation FullDecodeSpec

def cBundleValueOps (tag : Opcode) (low high ip : BitVec 64) (index : BitVec 2) :
    Option (List (ValueOp × List ValueArgument) × Option (List (ValueOp × List ValueArgument))) :=
  if (decode tag low high ip index).getLsbD 394 then
    let decoded := emittedRecord (decode tag low high ip index)
    some (if decoded.dst = 0 then [] else (cOrdinaryValueOps tag).map (bindValueOp decoded),
      (cFastValueOps tag).map (List.map (bindValueOp decoded)))
  else none

theorem bundleValueOps_match (tag : Opcode) (low high ip : BitVec 64) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format tag) low high index) :
    let decoded := sdmRecord tag (slotBits low high index) ip index
    cBundleValueOps tag low high ip index =
      some (if decoded.dst = 0 then [] else (ordinaryValueSpec tag).map (bindValueOp decoded),
        (fastValueSpec tag).map (List.map (bindValueOp decoded))) := by
  have present := (decodeComplete tag low high ip index).2.mpr encoding
  simp only [cBundleValueOps, present, if_true, decodedRecord_eq _ _ _ _ _ present,
    ordinaryValueOps_match, fastValueOps_match]

end IA64Alu

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

theorem frameOps_match (dst : IA64Tcg.Reg) (checked : Nat) (cached : Bool)
    (ip raw : BitVec 64) (slot : BitVec 32) :
    cFrameOps dst checked cached ip raw slot = frameOpsSpec dst checked cached ip raw slot := by
  unfold cFrameOps frameOpsSpec
  by_cases zero : dst = 0
  · simp [zero]
  by_cases staticReg : dst.val < 32
  · simp [zero, staticReg, show ¬ 32 ≤ dst.val by omega]
  have stack : 32 ≤ dst.val := by omega
  have covered : dst.val - 32 + 1 ≤ checked ↔ dst.val < 32 + checked := by omega
  simp [zero, staticReg, stack, covered]

theorem predicateGate_match (qp : IA64Tcg.Predicate) (known : Option Bool) :
    cPredicateGate qp known = predicateGateSpec qp known := by
  cases known with
  | none => simp [cPredicateGate, predicateGateSpec]
  | some truth => cases truth <;> simp [cPredicateGate, predicateGateSpec]

theorem debugOps_match (dynamic enabled : Bool) (ip : BitVec 64) (slot : BitVec 32) :
    cDebugOps dynamic enabled ip slot = debugOpsSpec dynamic enabled ip slot := by
  cases dynamic <;> cases enabled <;> rfl

def cBundleIrValueOps (caps : ValueCapabilities) (tag : Opcode)
    (low high ip : BitVec 64) (index : BitVec 2) :
    Option (List IrValueInsn × Option (List IrValueInsn)) :=
  (cBundleValueOps tag low high ip index).map fun (ordinary, fast) =>
    (ordinary.flatMap (cIrValue caps), fast.map (List.flatMap (cIrValue caps)))

theorem bundleIrValueOps_match (caps : ValueCapabilities) (tag : Opcode)
    (low high ip : BitVec 64) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format tag) low high index) :
    let decoded := sdmRecord tag (slotBits low high index) ip index
    cBundleIrValueOps caps tag low high ip index =
      some (if decoded.dst = 0 then [] else
        (ordinaryValueSpec tag).flatMap (irValueSpec caps ∘ bindValueOp decoded),
        (fastValueSpec tag).map (List.flatMap (irValueSpec caps ∘ bindValueOp decoded))) := by
  have wrappers : cIrValue caps = irValueSpec caps := funext (irValue_match caps)
  simp only [cBundleIrValueOps, bundleValueOps_match _ _ _ _ _ encoding, wrappers, Option.map_some]
  split <;> simp [List.flatMap_map, Function.comp_def]

def cBundleOrdinaryBody (caps : ValueCapabilities) (tag : Opcode)
    (low high ip : BitVec 64) (index : BitVec 2) (clear set : Nat → BitVec 64)
    (dirty : DirtyFacts) : Option (List IrValueInsn) :=
  (cBundleIrValueOps caps tag low high ip index).map fun (value, _) =>
    let fields := emittedRecord (decode tag low high ip index)
    value ++ List.flatMap (cIrValue caps ∘ bindNaTOp)
      (cOrdinaryPackedNaT (cOrdinaryNatKind tag) fields.dst fields.r2 fields.r3 clear set dirty)

theorem bundleOrdinaryBody_match (caps : ValueCapabilities) (tag : Opcode)
    (low high ip : BitVec 64) (index : BitVec 2) (clear set : Nat → BitVec 64)
    (dirty : DirtyFacts)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format tag) low high index) :
    let decoded := sdmRecord tag (slotBits low high index) ip index
    cBundleOrdinaryBody caps tag low high ip index clear set dirty =
      some ((if decoded.dst = 0 then [] else
        (ordinaryValueSpec tag).flatMap (irValueSpec caps ∘ bindValueOp decoded)) ++
        List.flatMap (irValueSpec caps ∘ bindNaTOp)
          (ordinaryPackedNaTSpec (ordinaryNatSpec tag) decoded.dst decoded.r2 decoded.r3 clear set dirty)) := by
  have present := (decodeComplete tag low high ip index).2.mpr encoding
  have wrappers : cIrValue caps = irValueSpec caps := funext (irValue_match caps)
  simp only [cBundleOrdinaryBody, bundleIrValueOps_match _ _ _ _ _ _ encoding, Option.map_some,
    decodedRecord_eq _ _ _ _ _ present, wrappers, ordinaryNatKind_match, packedOrdinary_match]
  rfl

def cBundleFastBody (caps : ValueCapabilities) (tag : Opcode)
    (low high ip : BitVec 64) (index : BitVec 2) (clear set : Nat → BitVec 64)
    (order : ReadEvaluation) : Option (List IrValueInsn) := do
  let (_, fast) ← cBundleIrValueOps caps tag low high ip index
  let values ← fast
  let kind ← cFastNaTKind tag
  let fields := emittedRecord (decode tag low high ip index)
  return values ++ List.flatMap (cIrValue caps ∘ bindNaTOp)
    (cFastPackedNat kind fields.dst fields.r2 fields.r3 fields.qp clear set order)

theorem bundleFastBody_match (caps : ValueCapabilities) (tag : Opcode)
    (low high ip : BitVec 64) (index : BitVec 2) (clear set : Nat → BitVec 64)
    (order : ReadEvaluation)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format tag) low high index) :
    let decoded := sdmRecord tag (slotBits low high index) ip index
    cBundleFastBody caps tag low high ip index clear set order = (do
      let schedule ← fastValueSpec tag
      let inputs ← fastNaTKindSpec tag
      return schedule.flatMap (irValueSpec caps ∘ bindValueOp decoded) ++
        List.flatMap (irValueSpec caps ∘ bindNaTOp)
          (fastPackedNatSpec inputs decoded.dst decoded.r2 decoded.r3 decoded.qp clear set order)) := by
  have present := (decodeComplete tag low high ip index).2.mpr encoding
  have wrappers : cIrValue caps = irValueSpec caps := funext (irValue_match caps)
  simp only [cBundleFastBody, bundleIrValueOps_match _ _ _ _ _ _ encoding,
    decodedRecord_eq _ _ _ _ _ present, wrappers, fastNaTKind_match, fastPackedNat_match]
  cases fastValueSpec tag <;> rfl

private def valueAndFrameComponents :=
  And.intro
    (And.intro (And.intro (And.intro bundleValueOps_match frameOps_match)
      (And.intro predicateGate_match debugOps_match)) controlShapeMatches)
    (And.intro (And.intro ordinaryNatKind_match dirtyOps_match)
      (And.intro bundleIrValueOps_match (And.intro bundleOrdinaryBody_match bundleFastBody_match)))

end IA64Alu
