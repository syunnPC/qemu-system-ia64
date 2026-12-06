/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open IA64Slot

structure AluSlotOptions where
  facts : IA64Tcg.Facts
  masksClear : Nat → BitVec 64
  masksSet : Nat → BitVec 64
  masksDirty : DirtyFacts
  knownRI : Option Word
  cachedSof : Bool
  dynamicDebug : Bool
  enabledDebug : Bool
  knownIC : Option Bool
  recordIIPA : Bool
  trackSuppression : Bool
  dynamicTrap : Bool
  singleStep : Bool
  virtual : Bool
  vaImplemented : Bool
  paImplemented : Bool
  nextGroup : Bool
  irqDeferred : Bool
  readOrder : ReadEvaluation
  valueCaps : ValueCapabilities

-- The control-effect tree keeps restart/history data dependencies.
-- Labels are scoped by their purpose in this slot. The lookup still
-- carries its native generic publication policy (direct exit or lookup).
inductive AluSlotOp where
  | control (op : Effect)
  | debug (op : DebugOp)
  | predicateBranch (cond : ValueCond) (qp : IA64Tcg.Predicate)
  | frame (op : FrameOp)
  | value (op : IrValueInsn)
  | afterPredicate
  | saveSuppression (mask : Word)
  | saveGroup (groupStart : Bool)
  | saveFaultSlot (ri : BitVec 32)
  | lookupOrExit (irqDeferred : Bool)

def normalIssueSpec (o : AluSlotOptions) (d : IA64Tcg.Slot) (body : List IrValueInsn) :
    List AluSlotOp :=
  let exec := List.map AluSlotOp.frame
    (frameOpsSpec d.dst o.facts.checkedSof o.cachedSof d.ip d.raw (BitVec.ofNat 32 d.ri.val)) ++
    body.map AluSlotOp.value
  match predicateGateSpec d.qp o.facts.predicate with
  | .nullified => []
  | .direct => exec
  | .skipWhen cond qp => [.predicateBranch cond qp] ++ exec ++ [.afterPredicate]

def useFast (d : IA64Tcg.Slot) (o : AluSlotOptions) : Prop :=
  o.facts.predicate = none ∧ d.qp ≠ 0 ∧
    0 < d.dst.val ∧ max (max d.dst.val d.r2.val) d.r3.val < 32

instance (d : IA64Tcg.Slot) (o : AluSlotOptions) : Decidable (useFast d o) := by
  unfold useFast
  infer_instance

def issueSpec (o : AluSlotOptions) (d : IA64Tcg.Slot) (body : List IrValueInsn)
    (fast : Option (List IrValueInsn)) : List AluSlotOp :=
  match fast with
  | some alternative =>
    if useFast d o then alternative.map AluSlotOp.value else normalIssueSpec o d body
  | none => normalIssueSpec o d body

def slotSpec (s : State) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (body : List IrValueInsn) (fast : Option (List IrValueInsn)) : List AluSlotOp :=
  let slot := IA64Add.realSlot d.ri
  let ri := BitVec.ofNat 64 d.ri.val
  let completion := SDM.successor d.ip slot false
  [.control (riShape o.knownRI ri)] ++
  (debugOpsSpec o.dynamicDebug o.enabledDebug d.ip (BitVec.ofNat 32 d.ri.val)).map .debug ++
  (if o.trackSuppression then [.saveSuppression ((1 <<< (37 : Nat)) |||
      (1 <<< (38 : Nat)) ||| (1 <<< (39 : Nat)) ||| (1 <<< (43 : Nat)) ||| (1 <<< (45 : Nat)))] else []) ++
  issueSpec o d body fast ++
  [.control (successShape o.knownIC o.recordIIPA o.trackSuppression d.ip),
   .control (trapShape s o.dynamicTrap o.singleStep o.virtual o.vaImplemented o.paImplemented d.ip slot),
   .control (advanceShape (some ri) d.ip slot)] ++
  (if o.trackSuppression then
    [.saveGroup o.nextGroup, .saveFaultSlot (completion.slot.setWidth 32), .lookupOrExit o.irqDeferred]
    else [])

def bundleSlotProgramSpec (s : State) (o : AluSlotOptions) (tag : Opcode)
    (decode : IA64Tcg.Slot) : List AluSlotOp :=
  let expand := irValueSpec o.valueCaps
  let data := if decode.dst = 0 then [] else (ordinaryValueSpec tag).flatMap (expand ∘ bindValueOp decode)
  let nat := List.flatMap (expand ∘ bindNaTOp)
    (ordinaryPackedNaTSpec (ordinaryNatSpec tag) decode.dst decode.r2 decode.r3 o.masksClear o.masksSet o.masksDirty)
  let fast := do
    let schedule ← fastValueSpec tag
    let inputs ← fastNaTKindSpec tag
    let fastNaT := fastPackedNatSpec inputs decode.dst decode.r2 decode.r3 decode.qp
      o.masksClear o.masksSet o.readOrder
    return schedule.flatMap (expand ∘ bindValueOp decode) ++ fastNaT.flatMap (expand ∘ bindNaTOp)
  slotSpec s o decode (data ++ nat) fast

end IA64Alu
