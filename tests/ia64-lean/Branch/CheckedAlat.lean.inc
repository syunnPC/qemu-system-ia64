/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.CheckAlatPublication

open IA64Branch.ChainEmission
open FullDecodeSpec (Observation Slot slotBits templateBits templateUnit validTemplate)
open FullDecodeImplementation
open IA64HelperEmitters (Host Metadata)
open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

structure Operands where
  qp : Fin 64
  src : Fin 128
  fp : Bool
  disp : Word

def metadata (host : Host) (fp : Bool) : Metadata :=
  if fp then (IA64HelperEmitters.compiled_check_load_alat_fp host).metadata
  else (IA64HelperEmitters.compiled_check_load_alat host).metadata

def expectedMetadata (fp : Bool) : Metadata :=
  IA64HelperEmitters.expectedMetadata
    ⟨if fp then "check_load_alat_fp" else "check_load_alat", .i64, [.env, .i32, .i32], 1⟩

theorem metadataMatches (host : Host) (fp : Bool) : metadata host fp = expectedMetadata fp := by
  cases host <;> cases fp <;> decide

def checkCall (publish : Nat → List Operand → List Operand → Metadata → List Operation)
    (site : Nat) (metadata : Metadata) (src : Fin 128) (clear : Bool) : List Op :=
  (publish site [⟨.i64, .branchDecision site⟩] [⟨.ptr, .env⟩,
    ⟨.i32, .i32 (BitVec.ofNat 32 src.val)⟩, ⟨.i32, .i32 (if clear then 1 else 0)⟩]
    metadata).map GenericIR.generic

def conditionalCheck (hitSite : Nat) (call : List Op) (branch : List Op) : List Op :=
  let failed : TcgValue Nat := .guard (16 * hitSite + 10)
  let done := 16 * hitSite + 11
  call ++ [.xorI64 failed (.branchDecision hitSite) (.literal 1), .brcondI64 false failed 0 done] ++
    branch ++ [.setLabel done]

def coreWith (complete : CompleteInputs → CompleteResult) (success : List Op)
    (m : Operands) (knownZero knownOne : Word) (full : Bool)
    (c : CompleteInputs) (checked : List Op → List Op) : CompleteResult :=
  let quiet := knownZero.getLsbD m.qp.val
  let skip := m.qp.val != 0 && !knownOne.getLsbD m.qp.val
  if quiet then ⟨false, ⟨c.chaining.allocated.val, success⟩⟩
  else
    let taken := complete {c with displacement := m.disp, hasSkip := skip}
    let gate := if skip then [.brcondI64 false (.pr m.qp) 0 6] else []
    let live := if full then checked taken.exit.code else taken.exit.code
    let post := (if skip then [.setLabel 6] else []) ++ success
    let noReturn := !full && !skip
    ⟨noReturn, {taken.exit with code := gate ++ live ++ if noReturn then [] else post}⟩

def sourceCore (host : Host) (abi : Abi) (site : Nat) (m : Operands)
    (x : PrepareInputs) (full clear : Bool) : CompleteResult :=
  let t := 16 * site + 9
  let call := checkCall (cAppendCall abi) t (metadata host m.fp) m.src clear
  coreWith (cCompleteDirect host abi site) (cSuccess host abi (16 * site + 3) x.complete)
    m x.knownZero x.knownOne full x.complete (conditionalCheck t call)

def coreIR (abi : Abi) (site : Nat) (m : Operands) (x : PrepareInputs) (full clear : Bool) : CompleteResult :=
  let t := 16 * site + 9
  let call := checkCall (appendCall abi) t (expectedMetadata m.fp) m.src clear
  coreWith (completeDirect abi site) (success abi (16 * site + 3) x.complete)
    m x.knownZero x.knownOne full x.complete (conditionalCheck t call)

theorem coreMatches (host : Host) (abi : Abi) (site : Nat) (m : Operands)
    (x : PrepareInputs) (full clear : Bool) :
    sourceCore host abi site m x full clear = coreIR abi site m x full clear := by
  have calls : cAppendCall abi = appendCall abi := by
    funext step outputs inputs info
    exact callPublication _ _ _ _ _
  have branches : cCompleteDirect host abi site = completeDirect abi site :=
    funext (directGeneratorPublication host abi site)
  simp only [sourceCore, coreIR, calls, branches, metadataMatches, successPublication]

def srcField (wire : Observation) : Fin 128 :=
  let b := wire.extractLsb' 202 7
  ⟨b.toNat, b.isLt⟩

def readRecord (wire : Observation) : Operands :=
  let q := wire.extractLsb' 218 6
  ⟨⟨q.toNat, q.isLt⟩, srcField wire, wire.getLsbD 10, cLongImmediate wire⟩

def sdOperands (raw : Slot) : Operands :=
  let q := raw.extractLsb' 0 6
  let r := raw.extractLsb' 6 7
  ⟨⟨q.toNat, q.isLt⟩, ⟨r.toNat, r.isLt⟩, raw.getLsbD 34,
    (raw.extractLsb' 36 1 ++ raw.extractLsb' 13 20 ++ 0#4).signExtend 64⟩

def wire (clear : Bool) :=
  if clear then cBundle remainingCHK_A_CLR pairCHK_A_CLR else cBundle remainingCHK_A pairCHK_A

def entry (clear : Bool) (low high : Word) (index : BitVec 2) : Prop :=
  let t := templateBits low
  let raw := slotBits low high index
  validTemplate t = true ∧ index < 3 ∧ ¬((t = 4 ∨ t = 5) ∧ index = 1) ∧
    templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit t index = mUnit ∧
    raw.extractLsb' 37 4 = 0 ∧
    (raw.extractLsb' 33 3 = (if clear then 5 else 4) ∨
     raw.extractLsb' 33 3 = (if clear then 7 else 6))

def expectedWire (clear : Bool) :=
  if clear then remainingBundle expectedCHK_A_CLR else remainingBundle expectedCHK_A

theorem wireMatches (clear : Bool) (low high ip : Word) (index : BitVec 2) :
    wire clear low high ip index = expectedWire clear low high ip index := by
  cases clear
  · exact remainingCHK_A_bundle _ _ _ _
  · exact remainingCHK_A_CLR_bundle _ _ _ _

set_option maxRecDepth 16384 in
set_option maxHeartbeats 1000000 in
private theorem recordFields (r : Slot) (ip : Word) (slot : BitVec 8) (fp : Bool)
    (isFp : r.getLsbD 34 = fp) :
    let wire := record mUnit r ip slot 0 (FullDecodeSpec.reg r 6 7) 0 0
      (checkDisplacement r) (if fp then 256 else 0)
    wire.getLsbD 394 = true ∧ readRecord wire = sdOperands r ∧
      cLongAddress wire = ip ∧ cLongRaw wire = r ∧ cLongFaultSlot wire = slot := by
  have fields (w : Word) :=
    let cell := record mUnit r ip slot 0 (FullDecodeSpec.reg r 6 7) 0 0 w
      (if fp then 256 else 0)
    show cell.getLsbD 394 = true ∧ cell.extractLsb' 218 6 = r.extractLsb' 0 6 ∧
      cell.extractLsb' 202 7 = r.extractLsb' 6 7 ∧ cell.getLsbD 10 = fp ∧
      cLongImmediate cell = w ∧ cLongAddress cell = ip ∧ cLongRaw cell = r ∧
      cLongFaultSlot cell = slot from by
      dsimp only [cell, record, FullDecodeSpec.reg, cLongImmediate, cLongAddress,
        cLongRaw, cLongFaultSlot]
      cases fp <;> bv_decide
  obtain ⟨live, qualifier, source, flag, disp, addr, raw, number⟩ := fields (checkDisplacement r)
  refine ⟨live, ?_, addr, raw, number⟩
  let make (bits : BitVec 6 × BitVec 7 × Bool × Word) : Operands :=
    ⟨⟨bits.1.toNat, bits.1.isLt⟩, ⟨bits.2.1.toNat, bits.2.1.isLt⟩,
      bits.2.2.1, bits.2.2.2⟩
  let w := record mUnit r ip slot 0 (FullDecodeSpec.reg r 6 7) 0 0
    (checkDisplacement r) (if fp then 256 else 0)
  have bits : (w.extractLsb' 218 6, w.extractLsb' 202 7, w.getLsbD 10, cLongImmediate w) =
      (r.extractLsb' 0 6, r.extractLsb' 6 7, r.getLsbD 34, checkDisplacement r) :=
    Prod.ext qualifier (Prod.ext source (Prod.ext (flag.trans isFp.symm) disp))
  exact congrArg make bits

theorem selection (clear : Bool) (low high ip : Word) (index : BitVec 2)
    (valid : entry clear low high index) :
    let decoded := wire clear low high ip index
    decoded.getLsbD 394 = true ∧ readRecord decoded = sdOperands (slotBits low high index) ∧
      cLongAddress decoded = ip ∧ cLongRaw decoded = slotBits low high index ∧
      cLongFaultSlot decoded = index.zeroExtend 8 := by
  dsimp
  rw [wireMatches]
  obtain ⟨t, i, unpaired, unit, major, selectors⟩ := valid
  generalize rawEq : slotBits low high index = r at *
  cases clear
  · simp only [expectedWire, remainingBundle, t, i, unpaired, true_and, and_self, if_true, Bool.false_eq_true, if_false, unit, rawEq]
    rcases selectors with gr | fr
    · have notFp : r.getLsbD 34 = false := by bv_decide
      change r.extractLsb' 33 3 = 4 at gr
      simp only [expectedCHK_A, major, gr, true_and, and_self, if_true]
      exact recordFields r ip _ false notFp
    · have isFp : r.getLsbD 34 = true := by bv_decide
      have notGr : r.extractLsb' 33 3 ≠ 4 := by bv_decide
      change r.extractLsb' 33 3 = 6 at fr
      simp only [expectedCHK_A, major, fr, notGr, true_and, and_self, if_true, if_false]
      exact recordFields r ip _ true isFp
  · simp only [expectedWire, remainingBundle, t, i, unpaired, true_and, and_self, if_true, Bool.false_eq_true, if_false, unit, rawEq]
    rcases selectors with gr | fr
    · have notFp : r.getLsbD 34 = false := by bv_decide
      change r.extractLsb' 33 3 = 5 at gr
      simp only [expectedCHK_A_CLR, major, gr, true_and, and_self, if_true]
      exact recordFields r ip _ false notFp
    · have isFp : r.getLsbD 34 = true := by bv_decide
      have notGr : r.extractLsb' 33 3 ≠ 5 := by bv_decide
      change r.extractLsb' 33 3 = 7 at fr
      simp only [expectedCHK_A_CLR, major, fr, notGr, true_and, and_self, if_true, if_false]
      exact recordFields r ip _ true isFp

def selectedCheck (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs) (full clear : Bool)
    (low high ip : Word) (index : BitVec 2) : Option CompleteResult :=
  let decoded := wire clear low high ip index
  if decoded.getLsbD 394 then
    let pc := prepareObservation x.prepare decoded index .short
    let input := {x with prepare := pc, stop := cStop ((cTemplate low).setWidth 5) index}
    some (cEnvelope host abi site input (sourceCore host abi site (readRecord decoded) (enter pc) full clear))
  else none

def referenceCheck (abi : Abi) (site : Nat) (x : SelectedInputs) (full clear : Bool)
    (low high ip : Word) (index : BitVec 2) : CompleteResult :=
  let r := slotBits low high index
  let m := sdOperands r
  let complete : CompleteInputs := { x.prepare.complete with
    sourceIp := ip
    displacement := m.disp
    completionSlot := index.zeroExtend 8 }
  let pc : PrepareInputs := { x.prepare with
    complete := complete
    qp := m.qp
    raw := r.zeroExtend 64
    slot := index.zeroExtend 8
    kind := .short }
  let input := {x with prepare := pc, stop := IA64Branch.B1.sdmStop (templateBits low) index}
  envelope abi site input (coreIR abi site m (enter pc) full clear)

theorem publication (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs) (full clear : Bool)
    (low high ip : Word) (index : BitVec 2) (valid : entry clear low high index) :
    selectedCheck host abi site x full clear low high ip index =
      some (referenceCheck abi site x full clear low high ip index) := by
  obtain ⟨live, fields, address, raw, fault⟩ := selection clear low high ip index valid
  have qp : (wire clear low high ip index).extractLsb' 218 6 =
      (slotBits low high index).extractLsb' 0 6 := by
    have h := congrArg (fun m : Operands => m.qp.val) fields
    exact BitVec.eq_of_toNat_eq h
  have disp := congrArg Operands.disp fields
  change cLongImmediate (wire clear low high ip index) = (sdOperands (slotBits low high index)).disp at disp
  simp only [selectedCheck, referenceCheck, live, if_true, coreMatches, envelopePublication, fields,
    prepareObservation, shortStop low index valid.1, address, raw, fault, qp, disp]
  rfl

abbrev chkAPublication (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs) (full : Bool)
    (low high ip : Word) (index : BitVec 2) := publication host abi site x full false low high ip index

abbrev chkAClrPublication (host : Host) (abi : Abi) (site : Nat) (x : SelectedInputs) (full : Bool)
    (low high ip : Word) (index : BitVec 2) := publication host abi site x full true low high ip index

end IA64Branch.CheckAlatPublication
