/- SPDX-License-Identifier: GPL-2.0-or-later -/

/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.FpsrEffects

open IA64Branch.ChainEmission (Word Op SelectedInputs)
open IA64Branch.FpStatusPublication (Kind Operands)
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi Operand Operation Ref)

structure Fault where
  isrCode : BitVec 8
  bundle : Word
  slot : BitVec 2
  deriving DecidableEq

structure State where
  fpsr : Word
  bundle : Word
  slot : BitVec 2

structure Outcome where
  fpsr : Word
  fault : Option Fault
  deriving DecidableEq

-- Intel SDM Vol. 1 Figures 5-2 and 5-3. The architectural
-- fields have explicit endpoints, separate from the C shift expression.
def status (fpsr : Word) (sf : BitVec 2) : BitVec 13 :=
  if sf = 0 then fpsr.extractLsb' 6 13
  else if sf = 1 then fpsr.extractLsb' 19 13
  else if sf = 2 then fpsr.extractLsb' 32 13
  else fpsr.extractLsb' 45 13

def writeStatus (fpsr : Word) (sf : BitVec 2) (status : BitVec 13) : Word :=
  if sf = 0 then fpsr.extractLsb' 19 45 ++ status ++ fpsr.extractLsb' 0 6
  else if sf = 1 then fpsr.extractLsb' 32 32 ++ status ++ fpsr.extractLsb' 0 19
  else if sf = 2 then fpsr.extractLsb' 45 19 ++ status ++ fpsr.extractLsb' 0 32
  else fpsr.extractLsb' 58 6 ++ status ++ fpsr.extractLsb' 0 45

def validMain (fpsr : Word) : Prop := fpsr.getLsbD 12 = false

def sdmControls (fpsr : Word) (andMask orMask : BitVec 7) : BitVec 7 :=
  let main := (status fpsr 0).extractLsb' 0 6
  ((0#1 ++ main) &&& andMask) ||| orMask

def reserved (sf : BitVec 2) (controls : BitVec 7) : Bool :=
  (sf == 0 && controls.getLsbD 6) || controls.extractLsb' 2 2 == 1

def reservedFault (s : State) : Outcome :=
  ⟨s.fpsr, some ⟨0x30, s.bundle, s.slot⟩⟩

def sdmSet (s : State) (sf : BitVec 2) (andMask orMask : BitVec 7) : Outcome :=
  let controls := sdmControls s.fpsr andMask orMask
  if reserved sf controls then reservedFault s else
    ⟨writeStatus s.fpsr sf ((status s.fpsr sf).extractLsb' 7 6 ++ controls), none⟩

def sdmClear (s : State) (sf : BitVec 2) : Outcome :=
  ⟨writeStatus s.fpsr sf ((0#6) ++ (status s.fpsr sf).extractLsb' 0 7), none⟩

def cShift (sf : BitVec 32) : Word := 6 + (sf &&& 3).zeroExtend 64 * 13

def cControls (fpsr : Word) (amask omask : BitVec 32) : Word :=
  (((fpsr >>> cShift 0) &&& 0x7f) &&& (amask.zeroExtend 64 &&& 0x7f)) |||
    (omask.zeroExtend 64 &&& 0x7f)

def cSet (s : State) (sf amask omask : BitVec 32) : Outcome :=
  let controls := cControls s.fpsr amask omask
  if ((sf &&& 3 == 0) && (controls &&& 0x40 != 0)) ||
      (controls >>> 2) &&& 3 == 1 then
    reservedFault s
  else
    ⟨(s.fpsr &&& ~~~(0x7f#64 <<< cShift sf)) ||| (controls <<< cShift sf), none⟩

def cClear (s : State) (sf : BitVec 32) : Outcome :=
  ⟨s.fpsr &&& ~~~(0x3f#64 <<< (cShift sf + 7)), none⟩

theorem clearRefines (s : State) (sf : BitVec 2) :
    cClear s (sf.zeroExtend 32) = sdmClear s sf := by
  have fields : sf = 0 ∨ sf = 1 ∨ sf = 2 ∨ sf = 3 := by bv_decide
  rcases fields with h | h | h | h <;>
    simp only [h, cClear, sdmClear, cShift, status, writeStatus, Outcome.mk.injEq,
      Nat.reduceAdd, and_true] <;> bv_decide

theorem controlBits (fpsr : Word) (a b : BitVec 7) (valid : validMain fpsr) :
    cControls fpsr (a.zeroExtend 32) (b.zeroExtend 32) = (sdmControls fpsr a b).zeroExtend 64 := by
  dsimp only [cControls, cShift, sdmControls, status, validMain, if_true] at *
  bv_decide

theorem setRefines (s : State) (sf : BitVec 2) (a b : BitVec 7) (valid : validMain s.fpsr) :
    cSet s (sf.zeroExtend 32) (a.zeroExtend 32) (b.zeroExtend 32) = sdmSet s sf a b := by
  dsimp only [cSet, sdmSet]
  rw [controlBits _ _ _ valid]
  generalize sdmControls s.fpsr a b = controls
  have fields : sf = 0 ∨ sf = 1 ∨ sf = 2 ∨ sf = 3 := by bv_decide
  rcases fields with h | h | h | h <;> rw [h]
  all_goals
    have cond (controls : BitVec 7) (sf : BitVec 2) :
      (((sf.zeroExtend 32 &&& 3 == 0) && (controls.zeroExtend 64 &&& 0x40 != 0)) ||
        (controls.zeroExtend 64 >>> 2) &&& 3 == 1) = reserved sf controls := by
      dsimp only [reserved]
      bv_decide
    rw [cond]
    split
    · rfl
    · simp only [cShift, status, writeStatus, Outcome.mk.injEq, and_true]
      bv_decide

abbrev Temps := Ref → Ref

def readRef (temps : Temps) : Ref → Ref
  | .extended site index => temps (.extended site index)
  | r => r

def argument (temps : Temps) (r : Ref) : Option (BitVec 32) :=
  match readRef temps r with
  | .i32 value => some value
  | _ => none

def resultFor (state : State) (temps : Temps) (meta : IA64HelperEmitters.Metadata)
    (args : List Operand) : Option Outcome :=
  match meta.label, args with
  | "fclrf", [env, field] =>
    if readRef temps env.ref = .env then (argument temps field.ref).map (cClear state) else none
  | "fsetc", [env, field, andMask, orMask] =>
    if readRef temps env.ref = .env then do
      let sf ← argument temps field.ref
      let a ← argument temps andMask.ref
      let b ← argument temps orMask.ref
      some (cSet state sf a b)
    else none
  | _, _ => none

def executeCalls (state : State) (temps : Temps) : List Operation → Option Outcome
  | [] => none
  | .extuI32I64 dst src :: rest =>
    executeCalls state (fun q => if q = dst then readRef temps src else temps q) rest
  | .call [] args desc :: rest =>
    (resultFor state temps desc args).orElse (fun () => executeCalls state temps rest)
  | _ :: rest => executeCalls state temps rest

open IA64Branch.FpStatusPublication (cCall callIR args outputs declaration callMatches)

theorem clearCall (host : Host) (abi : Abi) (site : Nat) (o : Operands) (s : State) :
    executeCalls s id (cCall host abi site .clearFlags o) = some (cClear s o.sf) := by
  rw [callMatches]
  cases abi with
  | mk pointer64 layout evenI64 =>
    cases pointer64 <;> cases layout <;>
      simp [callIR, IA64GenericTail.appendCall, args, outputs, declaration,
        IA64GenericTail.needsExtension, IA64GenericTail.usesI32, executeCalls,
        resultFor, argument, readRef, Option.orElse, IA64HelperEmitters.expectedMetadata]

theorem setCall (host : Host) (abi : Abi) (site : Nat) (o : Operands) (s : State) :
    executeCalls s id (cCall host abi site .setControls o) =
      some (cSet s o.sf o.andMask o.orMask) := by
  rw [callMatches]
  cases abi with
  | mk pointer64 layout evenI64 =>
    cases pointer64 <;> cases layout <;>
      simp [callIR, IA64GenericTail.appendCall, args, outputs, declaration,
        IA64GenericTail.needsExtension, IA64GenericTail.usesI32, executeCalls,
        resultFor, argument, readRef, Option.orElse, IA64HelperEmitters.expectedMetadata]

end IA64Branch.FpsrEffects
namespace IA64Branch.FpStatusPublication

open FullDecodeSpec (Observation Slot aBundle aBundleEncoding templateBits slotBits)
open FullDecodeImplementation
open IA64Branch.ChainEmission (Word)

def sdmOperands (raw : Slot) : Operands :=
  ⟨(raw.extractLsb' 34 2).zeroExtend 32, (raw.extractLsb' 13 7).zeroExtend 32,
    (raw.extractLsb' 20 7).zeroExtend 32⟩


private theorem tailStatus (k : Kind) (raw : Slot) :
    (FullDecodeSpec.aRecordTail (form k) raw).extractLsb' 186 8 =
      (raw.extractLsb' 34 2).zeroExtend 8 := by
  cases k <;>
    dsimp only [form, FullDecodeSpec.aRecordTail, FullDecodeSpec.aPred, FullDecodeSpec.reg]
  all_goals
    generalize FullDecodeSpec.aImm _ raw = imm
    bv_decide

private theorem recordProjection (k : Kind) (unit : FullDecodeSpec.UnitCode) (raw : Slot)
    (ip : Word) (index : BitVec 8) :
    cOperands (FullDecodeSpec.aRecord (form k) unit raw ip index) =
      ⟨((FullDecodeSpec.aRecordTail (form k) raw).extractLsb' 186 8).zeroExtend 32,
        (FullDecodeSpec.aR2 (form k) raw).zeroExtend 32,
        (FullDecodeSpec.aR3 (form k) raw).zeroExtend 32⟩ := by
  dsimp only [cOperands, FullDecodeSpec.aRecord]
  generalize FullDecodeSpec.aRecordTail (form k) raw = tail
  generalize FullDecodeSpec.aQualifier (form k) raw = qp
  generalize FullDecodeSpec.aR1 (form k) raw = r1
  generalize FullDecodeSpec.aR2 (form k) raw = r2
  generalize FullDecodeSpec.aR3 (form k) raw = r3
  simp only [Operands.mk.injEq]
  bv_decide


private theorem paramPack (sf : BitVec 2) (a b : BitVec 7) :
    (Operands.mk ((sf.zeroExtend 8).zeroExtend 32)
      ((a.zeroExtend 8).zeroExtend 32) ((b.zeroExtend 8).zeroExtend 32)) =
    ⟨sf.zeroExtend 32, a.zeroExtend 32, b.zeroExtend 32⟩ := by
  simp only [Operands.mk.injEq]
  bv_decide

private theorem recordOperands (k : Kind) (unit : FullDecodeSpec.UnitCode) (raw : Slot)
    (ip : Word) (index : BitVec 8) :
    cOperands (FullDecodeSpec.aRecord (form k) unit raw ip index) = sdmOperands raw := by
  let sf := (raw.extractLsb' 34 2).zeroExtend 8
  let first := FullDecodeSpec.aR2 (form k) raw
  let second := FullDecodeSpec.aR3 (form k) raw
  let make (s : BitVec 8) : Operands :=
    ⟨s.zeroExtend 32, first.zeroExtend 32, second.zeroExtend 32⟩
  calc
    _ = make ((FullDecodeSpec.aRecordTail (form k) raw).extractLsb' 186 8) :=
      recordProjection k unit raw ip index
    _ = make sf := congrArg make (tailStatus k raw)
    _ = _ := by
      cases k <;> dsimp only [make, sf, first, second, sdmOperands, form,
        FullDecodeSpec.aR2, FullDecodeSpec.aR3, FullDecodeSpec.reg]
      all_goals
        exact paramPack (raw.extractLsb' 34 2) (raw.extractLsb' 13 7) (raw.extractLsb' 20 7)

theorem rawOperands (k : Kind) (low high ip : Word) (index : BitVec 2)
    (admitted : legal k low high index) :
    cOperands (expectedBundle k low high ip index) = sdmOperands (slotBits low high index) := by
  obtain ⟨valid, bound, unit, row⟩ := admitted
  unfold expectedBundle aBundle
  simp only [valid, bound, true_and, if_true, decide_true]
  unfold FullDecodeSpec.aOpcode
  rw [if_pos ⟨unit, row⟩]
  exact recordOperands _ _ _ _ _

private theorem recordCoordinates (k : Kind) (unit : FullDecodeSpec.UnitCode)
    (raw : Slot) (ip : Word) (index : BitVec 8) :
    let wire := FullDecodeSpec.aRecord (form k) unit raw ip index
    cLongAddress wire = ip ∧ cLongFaultSlot wire = index ∧
      wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
  have pack (tail : BitVec 194) (r1 r2 r3 : BitVec 8) :
      let wire := 1#1 ++ unit.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index ++
        (raw.extractLsb' 0 6).zeroExtend 8 ++ r1 ++ r2 ++ r3 ++ tail
      cLongAddress wire = ip ∧ cLongFaultSlot wire = index ∧
        wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    dsimp only [cLongAddress, cLongFaultSlot]
    bv_decide
  cases k <;> exact pack _ _ _ _

theorem rawCoordinates (k : Kind) (low high ip : Word) (index : BitVec 2)
    (admitted : legal k low high index) :
    let wire := expectedBundle k low high ip index
    cLongAddress wire = ip ∧ cLongFaultSlot wire = index.zeroExtend 8 ∧
      wire.extractLsb' 218 6 = (slotBits low high index).extractLsb' 0 6 := by
  obtain ⟨valid, bound, unit, row⟩ := admitted
  unfold expectedBundle aBundle
  simp only [valid, bound, true_and, if_true, decide_true]
  unfold FullDecodeSpec.aOpcode
  rw [if_pos ⟨unit, row⟩]
  exact recordCoordinates _ _ _ _ _

end IA64Branch.FpStatusPublication

namespace IA64Branch.FpsrEffects

open IA64Branch.ChainEmission
open IA64Branch.FpStatusPublication
open IA64GenericBookkeeping (GenericIR)
open IA64HelperEmitters (Host)
open IA64GenericTail (Abi Operand Operation)
open FullDecodeSpec (slotBits templateBits)
open FullDecodeImplementation

def unchanged (s : State) : Outcome := ⟨s.fpsr, none⟩

def updateBundle (s : State) : Op → State
  | .movI64 .ip (.literal ip) => {s with bundle := ip}
  | _ => s

def helperOperation : Op → Option Operation
  | .generic x => some x
  | _ => none

def observeOperations (s : State) (code : List Op) : Outcome :=
  let setup := code.foldl updateBundle s
  let issued := code.filterMap helperOperation
  (executeCalls setup id issued).getD (unchanged s)

def observe (s : State) (pr : Fin 64 → Bool) : List Op → Outcome
  | .brcondI64 false (.pr q) 0 6 :: body =>
    if pr q then observeOperations s body else unchanged s
  | body => observeOperations s body

def qualifiersSound (x : SelectedInputs) (pr : Fin 64 → Bool) : Prop :=
  pr 0 = true ∧
    (x.prepare.knownZero.getLsbD x.prepare.qp.val = true → pr x.prepare.qp = false) ∧
    (x.prepare.knownOne.getLsbD x.prepare.qp.val = true → pr x.prepare.qp = true)

inductive ControlInstruction where
  | set | clear

def kind : ControlInstruction → Kind
  | .set => .setControls
  | .clear => .clearFlags

def checkedControls (r : ControlInstruction) (s : State) : Prop :=
  match r with
  | .set => validMain s.fpsr
  | .clear => True

def readSdm (r : ControlInstruction) (s : State) (o : Operands) : Outcome :=
  let field := o.sf.extractLsb' 0 2
  match r with
  | .set => sdmSet s field (o.andMask.extractLsb' 0 7) (o.orMask.extractLsb' 0 7)
  | .clear => sdmClear s field

def packet (host : Host) (abi : Abi) (site : Nat) (r : ControlInstruction)
    (x : SelectedInputs) (o : Operands) : List Op :=
  let p := x.prepare
  let dead := p.knownZero.getLsbD p.qp.val
  let skip := p.qp.val != 0 && !p.knownOne.getLsbD p.qp.val
  let before := if skip then [.brcondI64 false (.pr p.qp) 0 6] else []
  let after := if skip then [.setLabel 6] else []
  let call := (cCall host abi (16 * site + 9) (kind r) o).map GenericIR.generic
  if dead then [] else before ++ caller (kind r) site p call [] ++ after

theorem codeFactors (host : Host) (abi : Abi) (site : Nat) (r : ControlInstruction)
    (x : SelectedInputs) (o : Operands) :
    (cEmit host abi site (kind r) o x).exit.code =
      cPrefix host abi site x ++ packet host abi site r x o ++
        (cSuccess host abi (16 * site + 3) x.prepare.complete ++ cFallthrough host abi site x) := by
  cases r <;> rfl

private theorem shiftLow (sf : BitVec 32) : cShift sf = cShift ((sf.extractLsb' 0 2).zeroExtend 32) := by
  dsimp only [cShift]
  bv_decide

private theorem controlLow (fpsr : Word) (a b : BitVec 32) :
    cControls fpsr a b = cControls fpsr ((a.extractLsb' 0 7).zeroExtend 32)
      ((b.extractLsb' 0 7).zeroExtend 32) := by
  dsimp only [cControls, cShift]
  bv_decide

private theorem fieldLow (sf : BitVec 32) : sf &&& 3 = (sf.extractLsb' 0 2).zeroExtend 32 &&& 3 := by
  bv_decide

theorem clearFullArgs (s : State) (o : Operands) :
    cClear s o.sf = readSdm .clear s o := by
  unfold cClear readSdm
  rw [shiftLow]
  exact clearRefines s _

theorem setFullArgs (s : State) (o : Operands) (valid : validMain s.fpsr) :
    cSet s o.sf o.andMask o.orMask = readSdm .set s o := by
  unfold cSet readSdm
  dsimp only
  generalize o.sf = sf
  have norm := setRefines s (sf.extractLsb' 0 2) (o.andMask.extractLsb' 0 7)
    (o.orMask.extractLsb' 0 7) valid
  dsimp only [cSet] at norm
  rw [fieldLow sf, controlLow, shiftLow sf]
  exact norm

private theorem setupGeneric (s : State) (ops : List Operation) :
    (ops.map GenericIR.generic).foldl updateBundle s = s := by
  induction ops with
  | nil => rfl
  | cons op rest ih => simpa only [List.map_cons, List.foldl_cons, updateBundle] using ih

private theorem filterGeneric (ops : List Operation) :
    (ops.map GenericIR.generic).filterMap helperOperation = ops := by
  induction ops with
  | nil => rfl
  | cons op rest ih => simp only [List.map_cons, List.filterMap_cons, helperOperation, ih]

private theorem observePlain (s : State) (ops : List Operation) (skip : Bool) :
    observeOperations s ((ops.map GenericIR.generic) ++ if skip then [.setLabel 6] else []) =
      (executeCalls s id ops).getD (unchanged s) := by
  cases skip <;>
    simp only [observeOperations, Bool.false_eq_true, if_false, if_true, List.append_nil,
      List.foldl_append, List.filterMap_append, setupGeneric, filterGeneric, List.filterMap_cons,
      List.filterMap_nil, List.foldl_cons, List.foldl_nil, updateBundle, helperOperation]

private theorem observeSet (s : State) (ops : List Operation) (skip : Bool) (ip : Word)
    (slot : BitVec 8) :
    observeOperations s ([.movI64 .ip (.literal ip), .stI32 (slot.zeroExtend 32) .faultSlot] ++
      ops.map GenericIR.generic ++ if skip then [.setLabel 6] else []) =
      (executeCalls {s with bundle := ip} id ops).getD (unchanged s) := by
  cases skip <;>
    simp only [observeOperations, Bool.false_eq_true, if_false, if_true, List.append_nil,
      List.cons_append, List.nil_append, List.foldl_append, List.filterMap_append, setupGeneric,
      filterGeneric, List.filterMap_cons, List.filterMap_nil, List.foldl_cons, List.foldl_nil, updateBundle, helperOperation]

private theorem observeCaller (s : State) (r : ControlInstruction) (x : SelectedInputs)
    (host : Host) (abi : Abi) (site : Nat) (o : Operands) (skip : Bool)
    (domain : checkedControls r s)
    (faultIp : s.bundle = x.prepare.complete.sourceIp &&& 0xfffffffffffffff0#64) :
    observeOperations s (caller (kind r) site x.prepare
      ((cCall host abi (16 * site + 9) (kind r) o).map GenericIR.generic) [] ++
      if skip then [.setLabel 6] else []) = readSdm r s o := by
  cases r
  · dsimp only [kind, caller]
    rw [observeSet, setCall]
    rw [← faultIp]
    have same : {s with bundle := s.bundle} = s := by cases s <;> rfl
    rw [same, Option.getD_some, setFullArgs s o domain]
  · dsimp only [kind, caller]
    rw [observePlain, clearCall, Option.getD_some, clearFullArgs]

private theorem observeDirect (s : State) (pr : Fin 64 → Bool) (r : ControlInstruction)
    (site : Nat) (x : SelectedInputs) (ops : List Operation) :
    observe s pr (caller (kind r) site x.prepare (ops.map GenericIR.generic) []) =
      observeOperations s (caller (kind r) site x.prepare (ops.map GenericIR.generic) []) := by
  cases r <;> cases ops <;> rfl

-- The normal-entry projection interprets the explicit generic predicate
-- branch and helper packet. The shared prefix may stop at debug, and
-- the shared postlude may deliver a sequential native trap.
theorem packetEffects (host : Host) (abi : Abi) (site : Nat) (r : ControlInstruction)
    (x : SelectedInputs) (o : Operands) (s : State) (pr : Fin 64 → Bool)
    (facts : qualifiersSound x pr) (domain : checkedControls r s)
    (faultIp : s.bundle = x.prepare.complete.sourceIp &&& 0xfffffffffffffff0#64) :
    observe s pr (packet host abi site r x o) =
      (if pr x.prepare.qp then readSdm r s o else unchanged s) := by
  obtain ⟨p0, clear, set⟩ := facts
  by_cases dead : x.prepare.knownZero.getLsbD x.prepare.qp.val = true
  · simp [packet, dead, clear dead, observe, observeOperations, executeCalls]
  · let q := x.prepare.qp
    let call : List Op := (cCall host abi (16 * site + 9) (kind r) o).map GenericIR.generic
    let execute := caller (kind r) site x.prepare call []
    by_cases skip : (q.val != 0 && !x.prepare.knownOne.getLsbD q.val) = true
    · have code : packet host abi site r x o =
          .brcondI64 false (.pr q) 0 6 :: (execute ++ [.setLabel 6]) := by
        unfold packet
        simp only [q, call, execute, q] at skip ⊢
        rw [if_neg dead, if_pos skip, if_pos skip]
        rfl
      rw [code]
      change (if pr q then observeOperations s (execute ++ [.setLabel 6]) else unchanged s) =
        (if pr q then readSdm r s o else unchanged s)
      rw [show observeOperations s (execute ++ [.setLabel 6]) = readSdm r s o from
        observeCaller s r x host abi site o true domain faultIp]
    · have live : pr q = true := by
        by_cases known : x.prepare.knownOne.getLsbD q.val = true
        · exact set known
        · by_cases zero : q = 0
          · exact zero ▸ p0
          · exfalso
            apply skip
            have v : q.val ≠ 0 := fun e => zero (Fin.ext e)
            have bad : x.prepare.knownOne.getLsbD q.val = false := by
              cases h : x.prepare.knownOne.getLsbD q.val <;> simp_all
            have nz : (q.val != 0) = true := by simp [v]
            rw [nz, bad]
            rfl
      have code : packet host abi site r x o = execute := by
        unfold packet
        simp only [q, call, execute, q] at skip ⊢
        rw [if_neg dead, if_neg skip, if_neg skip]
        simp only [List.nil_append, List.append_nil]
      have semantic : observeOperations s execute = readSdm r s o := by
        simpa only [q, execute, call, Bool.false_eq_true, if_false, List.append_nil] using
          observeCaller s r x host abi site o false domain faultIp
      rw [code, observeDirect, semantic, if_pos live]

def selected (r : ControlInstruction) (x : SelectedInputs) (low high ip : Word)
    (index : BitVec 2) : SelectedInputs :=
  let wire := expectedBundle (kind r) low high ip index
  let p := prepareObservation x.prepare wire index .short
  let stop := IA64Branch.B1.sdmStop (templateBits low) index
  {x with prepare := p, stop := stop}

def withSlot (fpsr ip : Word) (index : BitVec 2) : State := ⟨fpsr, ip, index⟩

def rawExpected (r : ControlInstruction) (fpsr low high ip : Word) (index : BitVec 2)
    (pr : Fin 64 → Bool) : Outcome :=
  let raw := slotBits low high index
  let qp := raw.extractLsb' 0 6
  let s := withSlot fpsr ip index
  if pr ⟨qp.toNat, qp.isLt⟩ then readSdm r s (sdmOperands raw) else unchanged s

-- The architecture comparison is for the normal selected slot after the
-- shared prefix returns, with implementation-valid cached predicates.
-- It includes the precise FPSR effect or the synchronous fault request.
theorem normalSlot (host : Host) (abi : Abi) (site : Nat) (r : ControlInstruction)
    (x : SelectedInputs) (low high ip fpsr : Word) (index : BitVec 2) (pr : Fin 64 → Bool)
    (aligned : ip &&& 15#64 = 0) (assigned : legal (kind r) low high index)
    (facts : qualifiersSound (selected r x low high ip index) pr)
    (domain : checkedControls r (withSlot fpsr ip index)) :
    ∃ result : CompleteResult,
      cSlot host abi site (kind r) x low high ip index = some result ∧
      let y := selected r x low high ip index
      let body := packet host abi site r y (sdmOperands (slotBits low high index))
      result.exit.code = cPrefix host abi site y ++ body ++
          (cSuccess host abi (16 * site + 3) y.prepare.complete ++ cFallthrough host abi site y) ∧
      observe (withSlot fpsr ip index) pr body = rawExpected r fpsr low high ip index pr := by
  let y := selected r x low high ip index
  let operands := sdmOperands (slotBits low high index)
  refine ⟨cEmit host abi site (kind r) operands y, ?_, codeFactors host abi site r y operands, ?_⟩
  · have compared := IA64Branch.FpStatusPublication.publication (kind r) host abi site x low high ip index assigned
    rw [compared]
    simp only [slot, rawOperands (kind r) low high ip index assigned, emitMatches, selected, y, operands]
  · obtain ⟨address, slot, qp⟩ := rawCoordinates (kind r) low high ip index assigned
    have fa : (withSlot fpsr ip index).bundle =
        y.prepare.complete.sourceIp &&& 0xfffffffffffffff0#64 := by
      simp only [withSlot, y, selected, prepareObservation, address]
      bv_decide
    have status := packetEffects host abi site r y operands (withSlot fpsr ip index) pr facts domain fa
    rw [status]
    simp only [rawExpected, operands, y, selected, prepareObservation, qp]

theorem reservedPrecisionRequest (host : Host) (abi : Abi) (site : Nat)
    (s : State) (o : Operands) (valid : validMain s.fpsr)
    (pc : (sdmControls s.fpsr (o.andMask.extractLsb' 0 7) (o.orMask.extractLsb' 0 7)).extractLsb' 2 2 = 1) :
    executeCalls s id (cCall host abi site .setControls o) = some (reservedFault s) := by
  rw [setCall, setFullArgs s o valid]
  simp [readSdm, sdmSet, reserved, pc]

-- MFI carries the F slot in position 1. These bundles give each
-- family a concrete admitted raw encoding.
def exampleHigh : ControlInstruction → Word
  | .set => 0x800
  | .clear => 0xa00

def Family (r : ControlInstruction) : Prop :=
  legal (kind r) 0x0c (exampleHigh r) 1 ∧
  ∀ (host : Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) (low high ip fpsr : Word) (index : BitVec 2) (pr : Fin 64 → Bool),
    ip &&& 15#64 = 0 →
    legal (kind r) low high index →
    qualifiersSound (selected r x low high ip index) pr →
    checkedControls r (withSlot fpsr ip index) →
    ∃ result : CompleteResult,
      cSlot host abi site (kind r) x low high ip index = some result ∧
      let y := selected r x low high ip index
      let body := packet host abi site r y (sdmOperands (slotBits low high index))
      result.exit.code = cPrefix host abi site y ++ body ++
          (cSuccess host abi (16 * site + 3) y.prepare.complete ++ cFallthrough host abi site y) ∧
      observe (withSlot fpsr ip index) pr body = rawExpected r fpsr low high ip index pr

theorem family (r : ControlInstruction) : Family r := by
  constructor
  · cases r <;> unfold exampleHigh kind legal FullDecodeSpec.aBundleEncoding <;> decide
  · intro host abi site x low high ip fpsr index pr aligned assigned facts domain
    exact normalSlot host abi site r x low high ip fpsr index pr aligned assigned facts domain

theorem setControlFamily : Family .set := family _
theorem clearFlagsFamily : Family .clear := family _

end IA64Branch.FpsrEffects
