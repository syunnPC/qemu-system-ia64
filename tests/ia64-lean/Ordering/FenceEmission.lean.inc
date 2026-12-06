/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FenceEmission

open FullDecodeSpec FullDecodeImplementation IA64Add

-- Intel SDM Rev. 2.3, Vol. 3, “mf — Memory Fence” (3:168), defines
-- two M24 forms with the same PR[qp] guard. The SDM ordering and
-- acceptance actions are distinct. Here the endpoint is the TCG body.
inductive Form where
  | mf | mfA

def encodingForm : Form → FullDecodeSpec.Form
  | .mf => .mSystem 0 34 .noOperands
  | .mfA => .mSystem 0 35 .noOperands

def decodedWire : Form → Word → Word → Word → BitVec 2 → Observation
  | .mf => bundleMF
  | .mfA => bundleMF_A

private theorem wireContract (form : Form) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (encodingForm form) (decodedWire form) := by
  cases form
  · exact MF_complete
  · exact MF_A_complete

def encoding (form : Form) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm form) low high index

def projectedSlot (wire : Observation) : IA64Tcg.Slot :=
  ⟨0, 0, 0, (wire.extractLsb' 218 6).toFin, 0,
    wire.extractLsb' 234 64, Fin.ofNat' 3 (wire.extractLsb' 226 2).toNat,
    wire.extractLsb' 298 64, false, false, false, false⟩

def referenceDecoded (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  ⟨0, 0, 0, (raw.extractLsb' 0 6).toFin, 0, ip, Fin.ofNat' 3 index.toNat,
    raw.zeroExtend 64, false, false, false, false⟩

theorem record_matches (form : FullDecodeSpec.Form) (unit : UnitCode) (raw : Slot)
    (ip : Word) (index : BitVec 2) (qp : aQualifier form raw = reg raw 0 6) :
    projectedSlot (aRecord form unit raw ip (index.zeroExtend 8)) =
      referenceDecoded raw ip index := by
  let wire := aRecord form unit raw ip (index.zeroExtend 8)
  have qualifier : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    simp only [wire, aRecord, qp, reg]
    bv_decide
  have location : wire.extractLsb' 234 64 = ip := by
    unfold wire aRecord
    bv_decide
  have restart : wire.extractLsb' 226 2 = index := by
    unfold wire aRecord
    bv_decide
  have rawBits : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    unfold wire aRecord
    bv_decide
  change projectedSlot wire = _
  simp only [projectedSlot, referenceDecoded, qualifier, location, restart, rawBits]

-- TCGOp types and operands after generic emission. Label identities are
-- alpha-renamed because the branch has one freshly allocated skip label.
inductive Op where
  | mb (typeTag : Nat) (mask : BitVec 8)
  | brcondEqI64 (predicate : BitVec 6) (literal : Word)
  | setLabel
  deriving DecidableEq

def cachedPredicate (knownZero knownOne : Word) (qp : BitVec 6) : Option Bool :=
  if knownZero.getLsbD qp.toNat then some false
  else if knownOne.getLsbD qp.toNat then some true else none

def qualifierTrue (qp : BitVec 6) (runtime : BitVec 6 → Word) : Bool :=
  (qp == 0) || (runtime qp != 0)

def PredicateSound (knownZero knownOne : Word) (qp : BitVec 6)
    (runtime : BitVec 6 → Word) : Prop :=
  ∀ value, cachedPredicate knownZero knownOne qp = some value → qualifierTrue qp runtime = value

-- ia64_gen_prepare_insn performs static nullification before skip-label
-- creation. tcg_gen_mb allocates INDEX_op_mb even for serial system TCG.
def emittedBody (qp : BitVec 6) (known : Option Bool) : List Op :=
  if known = some false then []
  else if qp = 0 ∨ known = some true then [.mb 0 TraceOrder.Lowering.fence]
  else [.brcondEqI64 qp 0, .mb 0 TraceOrder.Lowering.fence, .setLabel]

def expectedBody (qp : BitVec 6) (known : Option Bool) : List Op :=
  match known with
  | some false => []
  | some true => [.mb 0 0x0f]
  | none => if qp = 0 then [.mb 0 0x0f] else [.brcondEqI64 qp 0, .mb 0 0x0f, .setLabel]

def executedMasks (runtime : BitVec 6 → Word) (skipped : Bool) : List Op → List (BitVec 8)
  | [] => []
  | .mb _ mask :: rest => if skipped then executedMasks runtime skipped rest
                         else mask :: executedMasks runtime skipped rest
  | .brcondEqI64 qp literal :: rest => executedMasks runtime (runtime qp == literal) rest
  | .setLabel :: rest => executedMasks runtime false rest

theorem emittedBody_matches (qp : BitVec 6) (known : Option Bool) :
    emittedBody qp known = expectedBody qp known := by
  cases known with
  | none => by_cases zero : qp = 0 <;> simp [emittedBody, expectedBody, zero, TraceOrder.Lowering.fence]
  | some b => cases b <;> simp [emittedBody, expectedBody, TraceOrder.Lowering.fence]

theorem qualifiedMasks (qp : BitVec 6) (knownZero knownOne : Word) (runtime : BitVec 6 → Word)
    (sound : PredicateSound knownZero knownOne qp runtime) :
    executedMasks runtime false (emittedBody qp (cachedPredicate knownZero knownOne qp)) =
      if qualifierTrue qp runtime then [0x0f] else [] := by
  rw [emittedBody_matches]
  cases knowledge : cachedPredicate knownZero knownOne qp with
  | some value => cases value <;> simp [expectedBody, executedMasks, sound _ knowledge]
  | none =>
    by_cases zero : qp = 0#6
    · simp [expectedBody, executedMasks, qualifierTrue, zero]
    · by_cases predicate : runtime qp = 0#64 <;>
        simp [expectedBody, executedMasks, qualifierTrue, zero, predicate]

def runtimePredicate (s : Joined α) (qp : BitVec 6) : Word :=
  if s.data.pr qp.toFin then 1 else 0

-- After execution reaches the fence body, it only affects the ordering stream.
def sourceOutcome (s : Joined α) (ops : List Op) : IA64Tcg.Outcome α :=
  if (executedMasks (runtimePredicate s) false ops).isEmpty then .nullified s.data
  else .committed s.data

def referenceOutcome (s : Joined α) (qp : BitVec 6) : IA64Tcg.Outcome α :=
  if IA64Tcg.SDM.qualified s.data qp.toFin then .committed s.data else .nullified s.data

private theorem runtimeQualifier (s : Joined α) (qp : BitVec 6) :
    qualifierTrue qp (runtimePredicate s) = IA64Tcg.SDM.qualified s.data qp.toFin := by
  have zero : qp.toFin = 0 ↔ qp = 0#6 := by
    constructor
    · intro h
      exact congrArg BitVec.ofFin h
    · intro h
      exact congrArg BitVec.toFin h
  by_cases qpZero : qp = 0#6
  · simp [qualifierTrue, runtimePredicate, IA64Tcg.SDM.qualified, qpZero, zero.mpr qpZero]
  · have finNonzero : qp.toFin ≠ 0 := fun h => qpZero (zero.mp h)
    have bitFalse : (qp == 0#6) = false := beq_eq_false_iff_ne.mpr qpZero
    have finFalse : (qp.toFin == 0) = false := beq_eq_false_iff_ne.mpr finNonzero
    cases pred : s.data.pr qp.toFin <;>
      simp [qualifierTrue, runtimePredicate, IA64Tcg.SDM.qualified, bitFalse, finFalse, pred]

theorem projectedSlot_matches (form : Form) (low high ip : Word) (index : BitVec 2)
    (legal : encoding form low high index) :
    projectedSlot (decodedWire form low high ip index) =
      referenceDecoded (slotBits low high index) ip index := by
  rw [(wireContract form low high ip index).1]
  obtain ⟨valid, inRange, unit, bits⟩ := legal
  simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro unit bits)]
  apply record_matches
  cases form <;> rfl

theorem bundleFenceRefines {α : Type} (form : Form) (low high ip : Word) (index : BitVec 2)
    (s : Joined α) (context : Context) (knownZero knownOne : Word)
    (legal : encoding form low high index) :
    let i := referenceDecoded (slotBits low high index) ip index
    let qp := (slotBits low high index).extractLsb' 0 6
    PredicateSound knownZero knownOne qp (runtimePredicate s) →
    EntryFacts s i {context with stopAfter := templateAddStop (templateBits low) index} →
    let wire := decodedWire form low high ip index
    let emittedQp := wire.extractLsb' 218 6
    let ops := emittedBody emittedQp (cachedPredicate knownZero knownOne emittedQp)
    wire.getLsbD 394 = true ∧
      ops = expectedBody qp (cachedPredicate knownZero knownOne qp) ∧
      executedMasks (runtimePredicate s) false ops =
        (if IA64Tcg.SDM.qualified s.data qp.toFin then [0x0f] else []) ∧
      emittedSlot s (projectedSlot wire) (sourceOutcome s ops)
          {context with stopAfter := cStop (templateBits low) index} =
        referenceSlot s i (referenceOutcome s qp)
          {context with stopAfter := templateAddStop (templateBits low) index} := by
  dsimp
  intro sound entry
  have contract := wireContract form low high ip index
  have allocated := contract.2.mpr legal
  have record := projectedSlot_matches form low high ip index legal
  have qualifier := congrArg IA64Tcg.Slot.qp record
  have qp : (decodedWire form low high ip index).extractLsb' 218 6 =
      (slotBits low high index).extractLsb' 0 6 := by
    exact congrArg BitVec.ofFin qualifier
  have stop := emittedStop_matches (templateBits low) index legal.1
  rw [record, qp, stop]
  have masks := qualifiedMasks _ knownZero knownOne (runtimePredicate s) sound
  rw [runtimeQualifier] at masks
  refine ⟨allocated, emittedBody_matches _ _, masks, ?_⟩
  unfold sourceOutcome referenceOutcome
  rw [masks]
  cases IA64Tcg.SDM.qualified s.data ((slotBits low high index).extractLsb' 0 6).toFin <;>
    exact emittedSlot_eq _ _ _ _ entry

end IA64FenceEmission
