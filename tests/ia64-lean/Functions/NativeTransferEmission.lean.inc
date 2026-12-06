/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace NativeTransferEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Label Flags GenericOptions GenericIR LinearOp)
open IA64GenericBookkeeping (TcgValue moveIR andIR orIR)
set_option linter.unusedVariables false

inductive Kind where
  | toBranch | fromBranch | fromPredicate | toPredicate | fromIp | fromUserMask | fromPsr | fromRegion
  deriving DecidableEq

abbrev Instruction := NativeBranchRead.Instruction

def Kind.decode (tag : Kind) : Word → Word → Word → BitVec 2 → Observation :=
  match tag with
  | .toBranch => bundleMOV_GRBR
  | .fromBranch => bundleMOV_BRGR
  | .fromPredicate => bundleMOV_PRGR
  | .toPredicate => bundleMOV_GRPR
  | .fromIp => bundleMOV_CURRENT_IP
  | .fromUserMask => bundleMOV_UMGR
  | .fromPsr => bundleMOV_PSRGR
  | .fromRegion => bundleMOV_RRGR

def Kind.project (tag : Kind) (wire : Observation) : Instruction :=
  match tag with
  | .toBranch => NativeBranchWrite.projected wire
  | .fromBranch => NativeBranchRead.projected wire
  | .fromPredicate => ⟨NativePredicateRead.projected wire, 0⟩
  | .toPredicate => ⟨NativePredicateWrite.projected wire, 0⟩
  | .fromIp | .fromUserMask | .fromPsr => ⟨{ IA64Add.projectedADD wire with r2 := 0, r3 := 0, imm := 0 }, 0⟩
  | .fromRegion => ⟨{ IA64Add.projectedADD wire with r3 := 0, imm := 0 }, 0⟩

def Kind.record (tag : Kind) (raw : Slot) (ip : Word) (index : BitVec 2) : Instruction :=
  match tag with
  | .toBranch => NativeBranchWrite.sdmRecord raw ip index
  | .fromBranch => NativeBranchRead.sdmRecord raw ip index
  | .fromPredicate => ⟨NativePredicateRead.sdmRecord raw ip index, 0⟩
  | .toPredicate => ⟨NativePredicateWrite.sdmRecord raw ip index, 0⟩
  | .fromIp | .fromUserMask | .fromPsr => ⟨{ NativePredicateRead.sdmRecord raw ip index with r2 := 0 }, 0⟩
  | .fromRegion => ⟨{ NativePredicateRead.sdmRecord raw ip index with r2 := (raw.extractLsb' 20 7).toFin }, 0⟩

def Kind.encoding (tag : Kind) (low high : Word) (index : BitVec 2) : Prop :=
  match tag with
  | .toBranch => NativeBranchWrite.sdmEncoding low high index
  | .fromBranch => NativeBranchRead.sdmEncoding low high index
  | .fromPredicate => NativePredicateRead.sdmEncoding low high index
  | .toPredicate => NativePredicateWrite.sdmEncoding low high index
  | .fromIp => aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.iMisc .fromIp) low high index
  | .fromUserMask => aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.mSystem 1 33 .fromStatus) low high index
  | .fromPsr => aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.mSystem 1 37 .fromStatus) low high index
  | .fromRegion => aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (.mSystem 1 16 .fromRegion) low high index

theorem selected (tag : Kind) (low high ip : Word) (index : BitVec 2) :
    (tag.decode low high ip index).getLsbD 394 = true ↔ tag.encoding low high index := by
  cases tag
  · exact (MOV_GRBR_complete low high ip index).2
  · exact (MOV_BRGR_complete low high ip index).2
  · exact (MOV_PRGR_complete low high ip index).2
  · exact (MOV_GRPR_complete low high ip index).2
  · exact (MOV_CURRENT_IP_complete low high ip index).2
  · exact (MOV_UMGR_complete low high ip index).2
  · exact (MOV_PSRGR_complete low high ip index).2
  · exact (MOV_RRGR_complete low high ip index).2

private theorem ipFields (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    Kind.fromIp.project (aRecord (.iMisc .fromIp) u raw ip (index.zeroExtend 8)) =
      Kind.fromIp.record raw ip index := by
  let wire := aRecord (.iMisc .fromIp) u raw ip (index.zeroExtend 8)
  have dst : wire.extractLsb' 210 7 = raw.extractLsb' 6 7 := by
    dsimp [wire, aRecord, aR1, reg]
    bv_decide
  have qp : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    dsimp [wire, aRecord, aQualifier, reg]
    bv_decide
  have address : wire.extractLsb' 234 64 = ip := by
    dsimp [wire, aRecord]
    bv_decide
  have instruction : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp [wire, aRecord]
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    dsimp [wire, aRecord]
    bv_decide
  change Kind.fromIp.project wire = _
  simp [Kind.project, Kind.record, IA64Add.projectedADD, IA64Add.wireRI,
    NativePredicateRead.sdmRecord, NativeBranchRead.sdmRecord, dst, qp, address, instruction, ri]

private theorem userMaskFields (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    Kind.fromUserMask.project (aRecord (.mSystem 1 33 .fromStatus) u raw ip (index.zeroExtend 8)) =
      Kind.fromUserMask.record raw ip index := by
  let wire := aRecord (.mSystem 1 33 .fromStatus) u raw ip (index.zeroExtend 8)
  have dst : wire.extractLsb' 210 7 = raw.extractLsb' 6 7 := by
    dsimp [wire, aRecord, aR1, reg]
    bv_decide
  have qp : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    dsimp [wire, aRecord, aQualifier, reg]
    bv_decide
  have address : wire.extractLsb' 234 64 = ip := by
    dsimp [wire, aRecord]
    bv_decide
  have instruction : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp [wire, aRecord]
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    dsimp [wire, aRecord]
    bv_decide
  change Kind.fromUserMask.project wire = _
  simp [Kind.project, Kind.record, IA64Add.projectedADD, IA64Add.wireRI,
    NativePredicateRead.sdmRecord, NativeBranchRead.sdmRecord, dst, qp, address, instruction, ri]

private theorem psrFields (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    Kind.fromPsr.project (aRecord (.mSystem 1 37 .fromStatus) u raw ip (index.zeroExtend 8)) =
      Kind.fromPsr.record raw ip index := by
  let wire := aRecord (.mSystem 1 37 .fromStatus) u raw ip (index.zeroExtend 8)
  have dst : wire.extractLsb' 210 7 = raw.extractLsb' 6 7 := by
    dsimp [wire, aRecord, aR1, reg]
    bv_decide
  have qp : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    dsimp [wire, aRecord, aQualifier, reg]
    bv_decide
  have address : wire.extractLsb' 234 64 = ip := by
    dsimp [wire, aRecord]
    bv_decide
  have instruction : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp [wire, aRecord]
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    dsimp [wire, aRecord]
    bv_decide
  change Kind.fromPsr.project wire = _
  simp [Kind.project, Kind.record, IA64Add.projectedADD, IA64Add.wireRI,
    NativePredicateRead.sdmRecord, NativeBranchRead.sdmRecord, dst, qp, address, instruction, ri]

private theorem rrFields (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    Kind.fromRegion.project (aRecord (.mSystem 1 16 .fromRegion) u raw ip (index.zeroExtend 8)) =
      Kind.fromRegion.record raw ip index := by
  let wire := aRecord (.mSystem 1 16 .fromRegion) u raw ip (index.zeroExtend 8)
  have dst : wire.extractLsb' 210 7 = raw.extractLsb' 6 7 := by
    dsimp [wire, aRecord, aR1, reg]
    bv_decide
  have r2 : wire.extractLsb' 202 7 = raw.extractLsb' 20 7 := by
    dsimp [wire, aRecord, aR2, reg]
    bv_decide
  have qp : wire.extractLsb' 218 6 = raw.extractLsb' 0 6 := by
    dsimp [wire, aRecord, aQualifier, reg]
    bv_decide
  have address : wire.extractLsb' 234 64 = ip := by
    dsimp [wire, aRecord]
    bv_decide
  have instruction : wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp [wire, aRecord]
    bv_decide
  have ri : wire.extractLsb' 226 2 = index := by
    dsimp [wire, aRecord]
    bv_decide
  change Kind.fromRegion.project wire = _
  simp [Kind.project, Kind.record, IA64Add.projectedADD, IA64Add.wireRI,
    NativePredicateRead.sdmRecord, NativeBranchRead.sdmRecord, dst, r2, qp, address, instruction, ri]

theorem record_matches (tag : Kind) (low high ip : Word) (index : BitVec 2)
    (admitted : tag.encoding low high index) :
    tag.project (tag.decode low high ip index) = tag.record (slotBits low high index) ip index := by
  cases tag
  · exact NativeBranchWrite.decodedRecord_matches _ _ _ _ admitted
  · exact NativeBranchRead.decodedRecord_matches _ _ _ _
      ((NativeBranchRead.selected_iff low high ip index).mpr admitted)
  · exact congrArg (fun slot => NativeBranchRead.Instruction.mk slot 0) (NativePredicateRead.decodedRecord_matches _ _ _ _ admitted)
  · exact congrArg (fun slot => NativeBranchRead.Instruction.mk slot 0) (NativePredicateWrite.decodedRecord_matches _ _ _ _ admitted)
  · obtain ⟨valid, inRange, form, encoding⟩ := admitted
    have recognized := (MOV_CURRENT_IP_complete low high ip index).1
    change Kind.fromIp.project (bundleMOV_CURRENT_IP low high ip index) = _
    rw [recognized]
    simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro form encoding), ipFields]

  · obtain ⟨valid, inRange, form, encoding⟩ := admitted
    have recognized := (MOV_UMGR_complete low high ip index).1
    change Kind.fromUserMask.project (bundleMOV_UMGR low high ip index) = _
    rw [recognized]
    simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro form encoding), userMaskFields]

  · obtain ⟨valid, inRange, form, encoding⟩ := admitted
    have recognized := (MOV_PSRGR_complete low high ip index).1
    change Kind.fromPsr.project (bundleMOV_PSRGR low high ip index) = _
    rw [recognized]
    simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro form encoding), psrFields]

  · obtain ⟨valid, inRange, form, encoding⟩ := admitted
    have recognized := (MOV_RRGR_complete low high ip index).1
    change Kind.fromRegion.project (bundleMOV_RRGR low high ip index) = _
    rw [recognized]
    simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro form encoding), rrFields]

theorem admittedTemplate (tag : Kind) (low high : Word) (index : BitVec 2)
    (admitted : tag.encoding low high index) : validTemplate (templateBits low) = true := by
  cases tag <;> exact admitted.1

structure Options extends GenericOptions where
  cpl : Option (BitVec 2)
  virtualization : Bool
  frameKnown : Bool
  checkedSof : BitVec 8
  natClear : Fin 2 → Word
  natSet : Fin 2 → Word
  dirty : Fin 2 → Word
  extract : Nat → Nat → Bool
  andImmediate : Word → Bool

def wordOf (r : IA64Tcg.Reg) : Fin 2 := Fin.ofNat' 2 (r.val / 64)

def cKnownNat (f : Options) (r : IA64Tcg.Reg) : Option Bool :=
  if r = 0 then some false
  else if f.natClear (wordOf r) &&& (1 <<< (r.val % 64)) != 0 then some false
  else if f.natSet (wordOf r) &&& (1 <<< (r.val % 64)) != 0 then some true else none

def knownNat (f : Options) (r : IA64Tcg.Reg) : Option Bool :=
  if r = 0 then some false
  else NativeRegisterEmission.specFact (f.natClear (wordOf r)) (f.natSet (wordOf r))
     ⟨r.val % 64, Nat.mod_lt _ (by decide)⟩

theorem knownNat_matches (f : Options) (r : IA64Tcg.Reg) :
    cKnownNat f r = knownNat f r := by
  unfold cKnownNat knownNat
  rw [← NativeRegisterEmission.cachedQualifier_matches]
  rfl

def grSource (r : IA64Tcg.Reg) : TcgValue Label :=
  if r = 0 then .literal 0 else .gr r

def grReference (r : IA64Tcg.Reg) : IA64GenericTail.Ref :=
  if r = 0 then .i64 0 else .gr r

-- Each instruction-local generated helper uses the site at which its
-- typed temps are allocated. Frame/NaT exception calls are site 0 of
-- the slot body, while a read_pr result uses site 1.
def cHelper (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (h : IA64GenericTail.Helper) : List GenericIR :=
  (IA64GenericTail.cEmitHelper host f.abi site h).map .generic

def helper (f : Options) (site : Nat) (h : IA64GenericTail.Helper) : List GenericIR :=
  (IA64GenericTail.emitHelper f.abi site h).map .generic

theorem helper_matches (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (h : IA64GenericTail.Helper) : cHelper host f site h = helper f site h := by
  simp [cHelper, helper, IA64GenericTail.helperPublication]

def illegal (issue : Nat → IA64GenericTail.Helper → List GenericIR) (site : Nat)
    (i : IA64Tcg.Slot) : List GenericIR :=
  moveIR .ip (.literal i.ip) ++
    issue site (.raiseException 2 i.ip i.raw (BitVec.ofNat 32 i.ri.val))

def natFault (issue : Nat → IA64GenericTail.Helper → List GenericIR) (site : Nat)
    (i : IA64Tcg.Slot) : List GenericIR :=
  moveIR .ip (.literal i.ip) ++ issue site (.raiseNaT 0 (i.ip ||| BitVec.ofNat 64 i.ri.val))

def checkPrivilege (issue : Nat → IA64GenericTail.Helper → List GenericIR) (f : Options)
    (site : Nat) (i : IA64Tcg.Slot) : List GenericIR :=
  let fault := [.stI64 (.literal 0x10) .isr] ++ moveIR .ip (.literal i.ip) ++
    issue site (.raiseException 25 i.ip i.raw (BitVec.ofNat 32 i.ri.val))
  match f.cpl with
  | some value => if value = 0 then [] else fault
  | none =>
    let temp := TcgValue.guard Label.privilegeGood
    andIR temp .psr (3#64 <<< 32) ++ [.brcondI64 false temp 0 .privilegeGood] ++
      fault ++ [.setLabel .privilegeGood]

def checkVirtualization (issue : Nat → IA64GenericTail.Helper → List GenericIR) (f : Options)
    (site : Nat) (i : IA64Tcg.Slot) : List GenericIR :=
  if f.virtualization then
    let temp := TcgValue.guard Label.virtualGood
    andIR temp .psr (1#64 <<< 46) ++ [.brcondI64 false temp 0 .virtualGood] ++
      moveIR .ip (.literal i.ip) ++
      issue site (.raiseException 33 i.ip i.raw (BitVec.ofNat 32 i.ri.val)) ++ [.setLabel .virtualGood]
  else []

def checkFrame (issue : Nat → IA64GenericTail.Helper → List GenericIR) (f : Options)
    (site : Nat) (i : IA64Tcg.Slot) : List GenericIR :=
  if i.dst = 0 then illegal issue site i
  else
    let threshold := i.dst.val - 32
    if 32 ≤ i.dst.val ∧ f.checkedSof.toNat < threshold + 1 then
      (if f.frameKnown then [] else [.ld8uCfmSofI32 site]) ++
        [.brcondSofGtuI32 f.frameKnown site (BitVec.ofNat 32 threshold) .frameGood] ++
        illegal issue site i ++ [.setLabel .frameGood]
    else []

def checkNaT (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (site : Nat) (i : IA64Tcg.Slot) (fact : Option Bool) : List GenericIR :=
  match fact with
  | some false => []
  | some true => natFault issue site i
  | none =>
    [.brcondTestEqI64 (.nat (wordOf i.dst)) (1 <<< (i.dst.val % 64)) .natGood] ++
      natFault issue site i ++ [.setLabel .natGood]

def dirtyWord (r : IA64Tcg.Reg) : Fin 2 := Fin.ofNat' 2 ((r.val - 32) / 64)

def cDirty (f : Options) (r : IA64Tcg.Reg) : List GenericIR :=
  let index := dirtyWord r
  let bit : Word := 1 <<< ((r.val - 32) % 64)
  if r.val < 32 || f.dirty index &&& bit != 0 then []
  else orIR (.dirty index) (.dirty index) bit

def specDirty (f : Options) (r : IA64Tcg.Reg) : List GenericIR :=
  let index := dirtyWord r
  let bit := (r.val - 32) % 64
  if r.val < 32 || (f.dirty index).getLsbD bit then []
  else orIR (.dirty index) (.dirty index) (1 <<< bit)

theorem dirty_matches (f : Options) (r : IA64Tcg.Reg) : cDirty f r = specDirty f r := by
  have bit := NativeRegisterEmission.mask_reads_bit (f.dirty (dirtyWord r))
    ⟨(r.val - 32) % 64, Nat.mod_lt _ (by decide)⟩
  simp only [cDirty, specDirty, ← bit]

def cNatClear (f : Options) (r : IA64Tcg.Reg) : List GenericIR :=
  let width := r.val % 64
  let mask : Word := ~~~(1#64 <<< width)
  let arg := TcgValue.nat (wordOf r)
  if mask &&& (mask + 1#64) == 0#64 && f.extract 0 width then
    [.extractI64 arg arg 0 width]
  else andIR arg arg mask

def specNatClear (f : Options) (r : IA64Tcg.Reg) : List GenericIR :=
  let arg := TcgValue.nat (wordOf r)
  if r.val % 64 = 63 ∧ f.extract 0 63 = true then [.extractI64 arg arg 0 63]
  else andIR arg arg (~~~(1#64 <<< (r.val % 64)))

theorem clear_matches (f : Options) (r : IA64Tcg.Reg) : cNatClear f r = specNatClear f r := by
  have basic (offset : BitVec 64) (within : offset < 64) :
      let mask : Word := ~~~(1#64 <<< offset)
      (mask &&& (mask + 1) = 0 ↔ offset = 63) := by
    bv_decide
  have pos : BitVec.ofNat 64 (r.val % 64) < 64 := by
    have hr := Nat.mod_lt r.val (by decide : 0 < 64)
    simpa [BitVec.lt_def, Nat.mod_eq_of_lt (show r.val % 64 < 2^64 by omega)] using hr
  have modulus : r.val % 64 < 2^64 := by
    have := Nat.mod_lt r.val (by decide : 0 < 64)
    omega
  have eqWidth : BitVec.ofNat 64 (r.val % 64) = 63 ↔ r.val % 64 = 63 := by
    constructor
    · intro h
      have value := congrArg BitVec.toNat h
      simpa [BitVec.toNat_ofNat, Nat.mod_eq_of_lt modulus] using value
    · intro h
      rw [h]
      rfl
  have mask := (basic (BitVec.ofNat 64 (r.val % 64)) pos).trans eqWidth
  have mask' : (~~~(1#64 <<< (r.val % 64))) &&& (~~~(1#64 <<< (r.val % 64)) + 1) = 0 ↔
      r.val % 64 = 63 := by
    simpa [BitVec.shiftLeft_eq', BitVec.toNat_ofNat, Nat.mod_eq_of_lt modulus] using mask
  by_cases endpoint : r.val % 64 = 63
  · simp [cNatClear, specNatClear, endpoint, andIR]
  · have no : ¬ (~~~(1#64 <<< (r.val % 64))) &&&
        (~~~(1#64 <<< (r.val % 64)) + 1#64) = 0#64 := fun h => endpoint (mask'.mp h)
    simp [cNatClear, specNatClear, endpoint, no]

def writeReadResult (f : Options) (i : IA64Tcg.Slot) (value : TcgValue Label)
    (fact : Option Bool) (dirty clear : List GenericIR) : List GenericIR :=
  if i.dst = 0 then []
  else moveIR (.gr i.dst) value ++ dirty ++ (if fact = some false then [] else clear)

-- The extraction API can select a direct extract, a zero-extending
-- extract followed by a shift, a shift-and, or a shift pair. For the
-- one-bit AND, generic ANDI may itself select extract(0, 1).
def bitMaskIR (f : Options) (dst src : TcgValue Label) : List GenericIR :=
  if f.extract 0 1 then [.extractI64 dst src 0 1]
  else [.andI64 dst src (.literal 1)]

def extractBit (f : Options) (dst src : TcgValue Label) (position : Nat) : List GenericIR :=
  if position + 1 = 64 then [.shrI64 dst src 63]
  else if f.extract position 1 then [.extractI64 dst src position 1]
  else if position = 0 then bitMaskIR f dst src
  else if f.extract 0 (position + 1) then
    [.extractI64 dst src 0 (position + 1), .shrI64 dst dst position]
  else if f.andImmediate 1 then
    [.shrI64 dst src position] ++ bitMaskIR f dst dst
  else [.shlI64 dst src (63 - position), .shrI64 dst dst 63]

noncomputable def writePredicates (f : Options)
    (issue : Nat → IA64GenericTail.Helper → List GenericIR) (i : IA64Tcg.Slot)
    (indices : Word → List Nat) (site : Nat) : List GenericIR :=
  let mask := i.imm &&& ~~~1
  if mask &&& ~~~0xffff == 0 && (List.range 64).countP mask.getLsbD ≤ 4 then
    (indices mask).flatMap (fun idx =>
      extractBit f (.pr (Fin.ofNat' 64 idx)) (grSource i.dst) idx) ++
      moveIR (.pr 0) (.literal 1)
  else issue site (.writePrGr (grReference i.dst) i.imm)

noncomputable def body (tag : Kind) (x : Instruction) (f : Options)
    (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (nat sourceNat : Option Bool) (dirty clear : List GenericIR) (indices : Word → List Nat)
    (site : Nat) : List GenericIR :=
  let i := x.slot
  match tag with
  | .toBranch =>
    checkNaT issue site i nat ++ moveIR (.br x.branch) (grSource i.dst)
  | .fromBranch =>
    checkFrame issue f site i ++ writeReadResult f i (.br x.branch) nat dirty clear
  | .fromPredicate =>
    checkFrame issue f site i ++ (if i.dst = 0 then []
      else issue (site + 1) .readPr ++ writeReadResult f i (.packedPr (site + 1)) nat dirty clear)
  | .toPredicate =>
    checkNaT issue site i nat ++ writePredicates f issue i indices (site + 1)
  | .fromIp =>
    checkFrame issue f site i ++ writeReadResult f i (.literal i.ip) nat dirty clear
  | .fromUserMask =>
    checkFrame issue f site i ++ andIR (.statusMask site) .psr 0x3e ++
      writeReadResult f i (.statusMask site) nat dirty clear
  | .fromPsr =>
    checkFrame issue f site i ++ checkPrivilege issue f (site + 1) i ++
      checkVirtualization issue f (site + 2) i ++
      andIR (.statusMask site) .psr (0xffffffff ||| (3#64 <<< 35)) ++
      writeReadResult f i (.statusMask site) nat dirty clear

  | .fromRegion =>
    checkFrame issue f site i ++ checkPrivilege issue f (site + 1) i ++
      checkNaT issue (site + 2) { i with dst := i.r2 } sourceNat ++
      checkVirtualization issue f (site + 3) i ++
      issue (site + 4) (.readRegion (grReference i.r2)) ++
      writeReadResult f i (.regionRead (site + 4)) nat dirty clear

noncomputable def cBody (tag : Kind) (x : Instruction) (f : Options) (host : IA64HelperEmitters.Host)
    (site : Nat) : List GenericIR :=
  body tag x f (cHelper host f) (cKnownNat f x.slot.dst) (cKnownNat f x.slot.r2)
    (cDirty f x.slot.dst) (cNatClear f x.slot.dst) NativePredicateMaskEmission.sparseIndices site

noncomputable def expectedBody (tag : Kind) (x : Instruction) (f : Options) (site : Nat) : List GenericIR :=
  body tag x f (helper f) (knownNat f x.slot.dst) (knownNat f x.slot.r2)
    (specDirty f x.slot.dst) (specNatClear f x.slot.dst) NativePredicateMaskEmission.expectedIndices site

theorem body_matches (tag : Kind) (x : Instruction) (f : Options)
    (host : IA64HelperEmitters.Host) (site : Nat) :
    cBody tag x f host site = expectedBody tag x f site := by
  have issue : cHelper host f = helper f := by funext n h; exact helper_matches host f n h
  have indices : NativePredicateMaskEmission.sparseIndices = NativePredicateMaskEmission.expectedIndices :=
    funext NativePredicateMaskEmission.ascendingIndices
  simp only [cBody, expectedBody, issue, knownNat_matches, dirty_matches, clear_matches, indices]

noncomputable def cLower (tag : Kind) (x : Instruction) (f : Options)
    (host : IA64HelperEmitters.Host) (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody tag x f host (5 * site))
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (5 * site) op

noncomputable def lower (tag : Kind) (x : Instruction) (f : Options) (site : Nat)
    (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (expectedBody tag x f (5 * site))
  | _ => NativeRegisterEmission.lower f.toGenericOptions (5 * site) op

theorem lower_matches (tag : Kind) (x : Instruction) (f : Options)
    (host : IA64HelperEmitters.Host) (site : Nat) (op : LinearOp) :
    cLower tag x f host site op = lower tag x f site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, body_matches, NativeRegisterEmission.lower_matches]

-- The single write_pr marker in the I24 shared sequence marks where
-- ia64_gen_prepare_insn/ia64_gen_system emit the register-specific body.
-- For all five opcodes this follows the identical qualifying branch,
-- before its closing label and the common success/retirement tail.
noncomputable def cBundle (tag : Kind) (low high ip : Word) (index : BitVec 2)
    (flags : Flags) (f : Options) (host : IA64HelperEmitters.Host) : Option (List GenericIR) :=
  let wire := tag.decode low high ip index
  if wire.getLsbD 394 then
    let x := tag.project wire
    let ops := NativeRegisterEmission.cI24Slot x.slot flags (cStop (templateBits low) index)
    NativeRegisterEmission.publish (cLower tag x f host) 0
      (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask ops)
  else none

noncomputable def expectedBundle (tag : Kind) (low high ip : Word) (index : BitVec 2)
    (flags : Flags) (f : Options) : Option (List GenericIR) := by
  classical
  exact if tag.encoding low high index then
    let x := tag.record (slotBits low high index) ip index
    let ops := NativeRegisterEmission.i24SlotIR x.slot flags (IA64Add.templateAddStop (templateBits low) index)
    NativeRegisterEmission.publish (lower tag x f) 0
      (NativeRegisterEmission.linear 0x28e000000000 ops)
  else none

theorem bundle_matches (tag : Kind) (low high ip : Word) (index : BitVec 2)
    (flags : Flags) (f : Options) (host : IA64HelperEmitters.Host) :
    cBundle tag low high ip index flags f host = expectedBundle tag low high ip index flags f := by
  by_cases admitted : tag.encoding low high index
  · have accepted := (selected tag low high ip index).mpr admitted
    have after := IA64Add.emittedStop_matches (templateBits low) index
      (admittedTemplate tag low high index admitted)
    simp only [cBundle, expectedBundle, if_pos accepted, if_pos admitted,
      record_matches _ _ _ _ _ admitted, after, NativeRegisterEmission.i24Slot_matches]
    have point : ∀ x, cLower tag x f host = lower tag x f := by
      intro x
      funext n op
      exact lower_matches _ _ _ _ _ _
    rw [point]
    rfl
  · have rejected : ¬ (tag.decode low high ip index).getLsbD 394 = true :=
      fun yes => admitted ((selected tag low high ip index).mp yes)
    simp only [cBundle, expectedBundle, if_neg rejected, if_neg admitted]

private theorem adaptedIsSome (tag : Kind) (x : Instruction) (f : Options) (site : Nat)
    (op : LinearOp) (supported : NativeRegisterEmission.Supported op) :
    (lower tag x f site op).isSome = true := by
  cases op <;> try exact supported f.toGenericOptions (5 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (tag : Kind) (x : Instruction) (f : Options)
    (site : Nat) (ops : List LinearOp)
    (supported : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower tag x f) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have h := adaptedIsSome tag x f site hd (supported hd List.mem_cons_self)
    have t := ih (site + 1) (fun op mem => supported op (List.mem_cons_of_mem _ mem))
    cases first : lower tag x f site hd <;>
      cases rest : NativeRegisterEmission.publish (lower tag x f) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

theorem genericPublication (tag : Kind) (low high ip : Word) (index : BitVec 2)
    (flags : Flags) (f : Options) (host : IA64HelperEmitters.Host) :
    cBundle tag low high ip index flags f host = expectedBundle tag low high ip index flags f ∧
      (tag.encoding low high index → (cBundle tag low high ip index flags f host).isSome = true) := by
  have equality := bundle_matches tag low high ip index flags f host
  refine ⟨equality, ?_⟩
  intro admitted
  rw [equality]
  simp only [expectedBundle, if_pos admitted]
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  exact NativeRegisterEmission.supportedSlot _ _ _ op
    (List.fst_mem_of_mem_zipIdx item) atOp raw selected



def Contract (tag : Kind) : Prop :=
  ∀ (low high ip : Word) (index : BitVec 2) (flags : Flags) (f : Options)
    (host : IA64HelperEmitters.Host),
    cBundle tag low high ip index flags f host = expectedBundle tag low high ip index flags f ∧
      (tag.encoding low high index → (cBundle tag low high ip index flags f host).isSome = true)

theorem toBranchPublication : Contract .toBranch := genericPublication .toBranch

theorem fromBranchPublication : Contract .fromBranch := genericPublication .fromBranch

theorem fromPredicatePublication : Contract .fromPredicate := genericPublication .fromPredicate

theorem toPredicatePublication : Contract .toPredicate := genericPublication .toPredicate

theorem fromIpPublication : Contract .fromIp := genericPublication .fromIp

theorem fromUserMaskPublication : Contract .fromUserMask := genericPublication .fromUserMask

theorem fromPsrPublication : Contract .fromPsr := genericPublication .fromPsr

theorem fromRegionPublication : Contract .fromRegion := genericPublication .fromRegion

end NativeTransferEmission
