/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.Floating.MinMax

open FullDecodeImplementation

def encodingForm : Form → FullDecodeSpec.Form
  | .fmin => .f8 false 0x14 0x14
  | .fmax => .f8 false 0x15 0x15
  | .famin => .f8 false 0x16 0x16
  | .famax => .f8 false 0x17 0x17

def encoding (form : Form) (low high : Word) (slot : BitVec 2) : Prop :=
  FullDecodeSpec.aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (encodingForm form) low high slot

def wire : Form → Word → Word → Word → BitVec 2 → FullDecodeSpec.Observation
  | .fmin => bundleFMIN
  | .fmax => bundleFMAX
  | .famin => bundleFAMIN
  | .famax => bundleFAMAX

private theorem wireContract (form : Form) :
    FullDecodeSpec.BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (encodingForm form) (wire form) := by
  cases form
  · exact FMIN_complete
  · exact FMAX_complete
  · exact FAMIN_complete
  · exact FAMAX_complete

structure Instruction where
  fp : XmaInstruction
  sf : BitVec 2
  precision : BitVec 8

-- Reuse the common FP admission projection with f0 in the unused third
-- source position. f0 contributes no disabled-register-bank bits.
def fields (raw : FullDecodeSpec.Slot) (ip : Word) (slot : BitVec 2) : Instruction :=
  ⟨⟨⟨raw.extractLsb' 6 7, 0, raw.extractLsb' 13 7, raw.extractLsb' 20 7⟩,
    raw.extractLsb' 0 6, raw, ip, slot⟩, raw.extractLsb' 34 2, 0⟩

private def cFields (observation : FullDecodeSpec.Observation) : Instruction :=
  ⟨⟨⟨observation.extractLsb' 210 7, 0, observation.extractLsb' 202 7,
      observation.extractLsb' 194 7⟩, observation.extractLsb' 218 6,
    observation.extractLsb' 298 41, observation.extractLsb' 234 64,
    observation.extractLsb' 226 2⟩, observation.extractLsb' 154 2, observation.extractLsb' 146 8⟩

private def packed (unit : FullDecodeSpec.UnitCode) (raw : FullDecodeSpec.Slot)
    (ip : Word) (slot : BitVec 2) : FullDecodeSpec.Observation :=
  1#1 ++ unit.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ slot.zeroExtend 8 ++
    FullDecodeSpec.reg raw 0 6 ++ FullDecodeSpec.reg raw 6 7 ++
    FullDecodeSpec.reg raw 13 7 ++ FullDecodeSpec.reg raw 20 7 ++
    (FullDecodeSpec.reg raw 27 6 ++ 0#24 ++ FullDecodeSpec.reg raw 34 2 ++ 0#8 ++ 0#64 ++ 2#82)

private theorem packedTail (pred status : BitVec 8) :
    pred ++ 0#8 ++ 0#8 ++ 0#8 ++ status ++ 0#8 ++ 0#64 ++ 0#32 ++ 0#32 ++
      0#1 ++ 0#1 ++ 0#1 ++ 0#1 ++ 0#1 ++ 0#1 ++ 0#1 ++ 0#1 ++ 0#4 ++ 0#4 ++ 1#1 ++ 0#1 =
    pred ++ 0#24 ++ status ++ 0#8 ++ 0#64 ++ 2#82 := by bv_decide

private theorem packedRecord (opcode : BitVec 6) (unit : FullDecodeSpec.UnitCode)
    (raw : FullDecodeSpec.Slot) (ip : Word) (slot : BitVec 2) :
    FullDecodeSpec.aRecord (.f8 false opcode opcode) unit raw ip (slot.zeroExtend 8) =
      packed unit raw ip slot := by
  have tail : FullDecodeSpec.aRecordTail (.f8 false opcode opcode) raw =
      FullDecodeSpec.reg raw 27 6 ++ 0#24 ++ FullDecodeSpec.reg raw 34 2 ++ 0#8 ++ 0#64 ++ 2#82 := by
    simp only [FullDecodeSpec.aRecordTail, FullDecodeSpec.aPred, FullDecodeSpec.aBranchRegister,
      FullDecodeSpec.aStatusField, FullDecodeSpec.aFpPrecision, FullDecodeSpec.aImm,
      FullDecodeSpec.aPredUpdate, FullDecodeSpec.updateByRegister, FullDecodeSpec.updateByImmediate,
      FullDecodeSpec.memAcquire, FullDecodeSpec.memRelease, FullDecodeSpec.aUnc,
      FullDecodeSpec.aClearP2, FullDecodeSpec.aCheckFp, FullDecodeSpec.fpLoadAttributes, if_true]
    exact packedTail _ _
  unfold FullDecodeSpec.aRecord packed
  rw [tail] <;> rfl

private theorem packedFields (opcode : BitVec 6) (unit : FullDecodeSpec.UnitCode)
    (raw : FullDecodeSpec.Slot) (ip : Word) (slot : BitVec 2) :
    cFields (FullDecodeSpec.aRecord (.f8 false opcode opcode) unit raw ip (slot.zeroExtend 8)) =
      fields raw ip slot := by
  rw [packedRecord]
  let record := packed unit raw ip slot
  have destination : record.extractLsb' 210 7 = raw.extractLsb' 6 7 := by
    simp only [record, packed, FullDecodeSpec.reg]
    bv_decide
  have left : record.extractLsb' 202 7 = raw.extractLsb' 13 7 := by
    simp only [record, packed, FullDecodeSpec.reg]
    bv_decide
  have right : record.extractLsb' 194 7 = raw.extractLsb' 20 7 := by
    simp only [record, packed, FullDecodeSpec.reg]
    bv_decide
  have qp : record.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    simp only [record, packed, FullDecodeSpec.reg]
    bv_decide
  have bits : record.extractLsb' 298 41 = raw := by
    simp only [record, packed]
    bv_decide
  have address : record.extractLsb' 234 64 = ip := by
    simp only [record, packed]
    bv_decide
  have index : record.extractLsb' 226 2 = slot := by
    simp only [record, packed]
    bv_decide
  have status : record.extractLsb' 154 2 = raw.extractLsb' 34 2 := by
    simp only [record, packed, FullDecodeSpec.reg]
    bv_decide
  have precision : record.extractLsb' 146 8 = 0 := by
    simp only [record, packed]
    bv_decide
  change cFields record = _
  simp only [cFields, fields, destination, left, right, qp, bits, address, index, status, precision]

def cDecode (form : Form) (low high ip : Word) (slot : BitVec 2) : Option Instruction :=
  let observation := wire form low high ip slot
  if observation.getLsbD 394 then some (cFields observation) else none

theorem decode_matches (form : Form) (low high ip : Word) (slot : BitVec 2)
    (encoded : encoding form low high slot) :
    cDecode form low high ip slot = some (fields (FullDecodeSpec.slotBits low high slot) ip slot) := by
  obtain ⟨value, present⟩ := wireContract form low high ip slot
  unfold cDecode
  rw [if_pos (present.mpr encoded), value]
  obtain ⟨valid, bounded, unit, bits⟩ := encoded
  simp only [FullDecodeSpec.aBundle, valid, bounded, true_and, if_true,
    FullDecodeSpec.aOpcode, unit, bits]
  cases form <;> exact congrArg some (packedFields _ _ _ _ _)

structure Call where
  form : Form
  dest : BitVec 7
  left : BitVec 7
  right : BitVec 7
  context : BitVec 32

def cCall (form : Form) (decoded : Instruction) : Call :=
  ⟨form, decoded.fp.operands.destination, decoded.fp.operands.left, decoded.fp.operands.right,
    (decoded.sf.zeroExtend 32 &&& 3) ||| (decoded.precision.zeroExtend 32 <<< (2 : Nat))⟩

private theorem callStatus (form : Form) (decoded : Instruction) :
    (cCall form decoded).context.extractLsb' 0 2 = decoded.sf := by
  dsimp only [cCall]
  bv_decide

inductive Result where
  | nullified (state : State)
  | frontFault (request : XmaFaultRequest) (state : State)
  | helper (response : Option Fault × State)

def f8Projection (s : State) : FpWriteState := ⟨s.fr, s.psr, false⟩

def cStep (form : Form) (decoded : Instruction) (context : XmaContext)
    (read : BitVec 7 → Source) (s : State) : Result :=
  match cPrepareF2 context s.psr decoded.fp with
  | .nullified => .nullified s
  | .fault request => .frontFault request s
  | .dispatch =>
    let call := cCall form decoded
    .helper (implementation call.form s call.dest (read call.left) (read call.right) call.context)

def cBundle (form : Form) (low high ip : Word) (slot : BitVec 2) (context : XmaContext)
    (read : BitVec 7 → Source) (s : State) : Option Result :=
  (cDecode form low high ip slot).map fun decoded => cStep form decoded context read s

def sdmBundleStep (form : Form) (decoded : Instruction) (predicates : Predicates) (s : State) :
    Option Result :=
  match prepareF2 predicates s.psr decoded.fp with
  | .nullified => some (.nullified s)
  | .fault request => some (.frontFault request s)
  | .dispatch =>
    let ops := decoded.fp.operands
    (sdmStep form s ops.destination (s.fr ops.left) (s.fr ops.right) decoded.sf).map Result.helper

structure SourceFacts (s : State) (read : BitVec 7 → Source) (decoded : Instruction) : Prop where
  leftValid : canonicalSource (read decoded.fp.operands.left)
  rightValid : canonicalSource (read decoded.fp.operands.right)
  leftValue : sourceValue (read decoded.fp.operands.left) = s.fr decoded.fp.operands.left
  rightValue : sourceValue (read decoded.fp.operands.right) = s.fr decoded.fp.operands.right
  status : s.fpsr.getLsbD 12 = false
  operands : selectionDefined s (s.fr decoded.fp.operands.left)
    (s.fr decoded.fp.operands.right) decoded.sf

private theorem writable (predicates : Predicates) (psr : Word) (instruction : XmaInstruction)
    (admitted : prepareF2 predicates psr instruction = .dispatch) : 1 < instruction.operands.destination := by
  unfold prepareF2 at admitted
  split at admitted
  · contradiction
  · split at admitted
    · contradiction
    · exact BitVec.not_le.mp (by assumption)

-- The native slot has reached FP admission with materialized FR operands.
theorem bundle_refines (form : Form) (low high ip : Word) (slot : BitVec 2)
    (context : XmaContext) (read : BitVec 7 → Source) (s : State)
    (encoded : encoding form low high slot) (sound : XmaEntryFacts context (f8Projection s)) :
    let decoded := fields (FullDecodeSpec.slotBits low high slot) ip slot
    (prepareF2 context.predicates s.psr decoded.fp = .dispatch → SourceFacts s read decoded) →
    cBundle form low high ip slot context read s = sdmBundleStep form decoded context.predicates s := by
  intro decoded sources
  unfold cBundle
  rw [decode_matches form low high ip slot encoded]
  change some (cStep form decoded context read s) = sdmBundleStep form decoded context.predicates s
  have gate : cPrepareF2 context s.psr decoded.fp = prepareF2 context.predicates s.psr decoded.fp :=
    f2Admission context (f8Projection s) decoded.fp sound
  unfold cStep sdmBundleStep
  rw [gate]
  cases admit : prepareF2 context.predicates s.psr decoded.fp
  · rfl
  · rfl
  · have good := sources admit
    have ok := writable context.predicates s.psr decoded.fp admit
    have step := helper_refines form s _ (read decoded.fp.operands.left)
      (read decoded.fp.operands.right) (cCall form decoded).context ok good.leftValid good.rightValid
      good.status (by simpa only [callStatus, good.leftValue, good.rightValue] using good.operands)
    rw [callStatus, good.leftValue, good.rightValue] at step
    simp only [step, cCall]
    rfl

end IA64.Floating.MinMax
