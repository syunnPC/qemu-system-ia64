/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace SystemRegisterWriteEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Label Flags GenericIR LinearOp)
open NativeTransferEmission (Options cHelper helper checkPrivilege checkVirtualization
  checkNaT grSource grReference knownNat cKnownNat natFault wordOf)
open IA64GenericBookkeeping (TcgValue moveIR andIR)
open IA64GenericTail (Abi Ref Operand Operation)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

inductive Bank where
  | ibr | dbr | pmc | pmd | pkr (keyBits : BitVec 6)
  deriving DecidableEq

def readBank : Bank → SystemRegisterReadEmission.Bank
  | .ibr => .ibr
  | .dbr => .dbr
  | .pmc => .pmc
  | .pmd => .pmd
  | .pkr _ => .pkr

def format : Bank → Form
  | .ibr => .mSystem 1 2 .toIndexed
  | .dbr => .mSystem 1 1 .toIndexed
  | .pmc => .mSystem 1 4 .toIndexed
  | .pmd => .mSystem 1 5 .toIndexed
  | .pkr _ => .mSystem 1 3 .toIndexed

def decode : Bank → Word → Word → Word → BitVec 2 → Observation
  | .ibr => bundleMOV_GRIBR_INDEXED
  | .dbr => bundleMOV_GRDBR_INDEXED
  | .pmc => bundleMOV_GRPMC_INDEXED
  | .pmd => bundleMOV_GRPMD_INDEXED
  | .pkr _ => bundleMOV_GRPKR_INDEXED

def encoding (bank : Bank) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format bank) low high index

theorem decodeContract (bank : Bank) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format bank) (decode bank) := by
  cases bank
  · exact MOV_GRIBR_INDEXED_complete
  · exact MOV_GRDBR_INDEXED_complete
  · exact MOV_GRPMC_INDEXED_complete
  · exact MOV_GRPMD_INDEXED_complete
  · exact MOV_GRPKR_INDEXED_complete

def rawOperands (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  {SystemRegisterReadEmission.rawOperands raw ip index with dst := (raw.extractLsb' 13 7).toFin}

private def indexedRecord (bank : Bank) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) : Observation :=
  1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
    reg raw 0 6 ++ reg raw 13 7 ++ 0#8 ++ reg raw 20 7 ++ aRecordTail (format bank) raw

theorem recordPublication (bank : Bank) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) :
    IA64Add.projectedADD (aRecord (format bank) u raw ip (index.zeroExtend 8)) =
      rawOperands raw ip index := by
  have same : aRecord (format bank) u raw ip (index.zeroExtend 8) =
      indexedRecord bank u raw ip index := by cases bank <;> rfl
  rw [same]
  dsimp only [indexedRecord, IA64Add.projectedADD, rawOperands,
    SystemRegisterReadEmission.rawOperands, IA64Add.wireRI]
  generalize aRecordTail (format bank) raw = tail
  have fields :
      let w := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
        reg raw 0 6 ++ reg raw 13 7 ++ 0#8 ++ reg raw 20 7 ++ tail
      w.extractLsb' 210 7 = raw.extractLsb' 13 7 ∧ w.extractLsb' 202 7 = 0 ∧
      w.extractLsb' 194 7 = raw.extractLsb' 20 7 ∧ w.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧
      w.extractLsb' 234 64 = ip ∧ w.extractLsb' 226 2 = index ∧
      w.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp only [reg]
    bv_decide
  rcases fields with ⟨value, zero, r3, qp, loc, ri, bits⟩
  rw [value, zero, r3, qp, loc, ri, bits]
  rfl

def isNarrow (bank : Bank) : Bool := SystemRegisterReadEmission.narrow (readBank bank)

def cWriter (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (bank : Bank)
    (i : IA64Tcg.Slot) : List Operation :=
  let wrapper := match bank with
    | .ibr => IA64HelperEmitters.compiled_write_ibr host
    | .dbr => IA64HelperEmitters.compiled_write_dbr host
    | .pmc => IA64HelperEmitters.compiled_write_pmc_indexed host
    | .pmd => IA64HelperEmitters.compiled_write_pmd_indexed host
    | .pkr _ => IA64HelperEmitters.compiled_mov_grpkr_indexed_write host
  let index := if isNarrow bank then Ref.systemIndex32 site else grReference i.r3
  let handles := [Ref.env, index, grReference i.dst]
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map operand).toList
    (wrapper.inputs.map operand) wrapper.metadata

def writer (abi : Abi) (site : Nat) (bank : Bank) (i : IA64Tcg.Slot) : List Operation :=
  let symbol := match bank with
    | .ibr => "write_ibr"
    | .dbr => "write_dbr"
    | .pmc => "write_pmc_indexed"
    | .pmd => "write_pmd_indexed"
    | .pkr _ => "mov_grpkr_indexed_write"
  let index := if isNarrow bank then Operand.mk .i32 (.systemIndex32 site)
    else Operand.mk .i64 (grReference i.r3)
  let signature := if isNarrow bank then "void (CPUArchState *, uint32_t, uint64_t)"
    else "void (CPUArchState *, uint64_t, uint64_t)"
  let typemask := if isNarrow bank then 2224 else 2352
  IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩, index, ⟨.i64, grReference i.dst⟩]
    ⟨"helper_info_" ++ symbol, "helper_" ++ symbol, signature, symbol, typemask, 0⟩

theorem writerPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (bank : Bank) (i : IA64Tcg.Slot) : cWriter host abi site bank i = writer abi site bank i := by
  cases host <;> cases bank <;> simp only [cWriter, IA64GenericTail.callPublication] <;> rfl

def valueNaT (issue : Nat → IA64GenericTail.Helper → List GenericIR) (site : Nat)
    (i : IA64Tcg.Slot) (fact : Option Bool) : List GenericIR :=
  match fact with
  | some false => []
  | some true => natFault issue site i
  | none =>
    [.brcondTestEqI64 (.nat (wordOf i.dst)) (1 <<< (i.dst.val % 64)) .writeValueNatGood] ++
      natFault issue site i ++ [.setLabel .writeValueNatGood]

def cAllowedPkr (keyBits : BitVec 6) : Word :=
  1 ||| 2 ||| 4 ||| 8 ||| ((((1 : Word) <<< keyBits.toNat) - 1) <<< 8)

def allowedPkr (keyBits : BitVec 6) : Word :=
  15 ||| ((((1 : Word) <<< keyBits.toNat) - 1) <<< 8)

theorem allowedPkrPublication (keyBits : BitVec 6) : cAllowedPkr keyBits = allowedPkr keyBits := rfl

theorem allowedPkrComplementPlain (keyBits : BitVec 6) :
    IA64GenericBookkeeping.plainAndMask (~~~ allowedPkr keyBits) := by
  simp only [IA64GenericBookkeeping.plainAndMask, allowedPkr]
  bv_decide

def reservedValue (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (sourceMask : Bool) (site : Nat) (bank : Bank) (i : IA64Tcg.Slot) : List GenericIR :=
  match bank with
  | .pkr keyBits =>
    let mask := ~~~ (if sourceMask then cAllowedPkr keyBits else allowedPkr keyBits)
    let forbidden : TcgValue Label := .guard .systemReservedGood
    (if sourceMask then andIR forbidden (grSource i.dst) mask
     else [.andI64 forbidden (grSource i.dst) (.literal mask)]) ++
      [.brcondI64 false forbidden 0 .systemReservedGood, .stI64 (.literal 0x30) .isr] ++
      moveIR .ip (.literal i.ip) ++
      issue site (.raiseException 27 i.ip i.raw (BitVec.ofNat 32 i.ri.val)) ++ [.setLabel .systemReservedGood]
  | _ => []

theorem reservedValuePublication (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (site : Nat) (bank : Bank) (i : IA64Tcg.Slot) :
    reservedValue issue true site bank i = reservedValue issue false site bank i := by
  cases bank <;> simp [reservedValue, allowedPkrPublication, IA64GenericBookkeeping.andIR_plain,
    allowedPkrComplementPlain]

def buildBody (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (call : Nat → List Operation) (cIndex : Bool) (f : Options) (site : Nat) (bank : Bank)
    (i : IA64Tcg.Slot) (indexNat dataNat : Option Bool) : List GenericIR :=
  let callSite := site + 6
  let cast := if isNarrow bank then
    moveIR (.systemIndex64 callSite) (grSource i.r3) ++
      [.extrlI64I32 (.systemIndex32 callSite) (.systemIndex64 callSite)]
    else []
  checkPrivilege issue f site i ++
    checkNaT issue (site + 1) {i with dst := i.r3} indexNat ++
    valueNaT issue (site + 2) i dataNat ++
    SystemRegisterReadEmission.indexGuard cIndex issue f (site + 3) (readBank bank) i ++
    reservedValue issue cIndex (site + 4) bank i ++
    checkVirtualization issue f (site + 5) i ++ cast ++ (call callSite).map .generic

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat) (bank : Bank)
    (i : IA64Tcg.Slot) : List GenericIR :=
  buildBody (cHelper host f) (fun pos => cWriter host f.abi pos bank i) true f site bank i
    (cKnownNat f i.r3) (cKnownNat f i.dst)

def body (f : Options) (site : Nat) (bank : Bank) (i : IA64Tcg.Slot) : List GenericIR :=
  buildBody (helper f) (fun pos => writer f.abi pos bank i) false f site bank i
    (knownNat f i.r3) (knownNat f i.dst)

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (bank : Bank) (i : IA64Tcg.Slot) : cBody host f site bank i = body f site bank i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, body, buildBody, reservedValuePublication, SystemRegisterReadEmission.indexGuard, issue,
    writerPublication, SystemRegisterReadEmission.limitPublication, NativeTransferEmission.knownNat_matches]

def cLower (host : IA64HelperEmitters.Host) (f : Options) (bank : Bank) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody host f (12 * site) bank i)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (12 * site) op

def lower (f : Options) (bank : Bank) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (body f (12 * site) bank i)
  | _ => NativeRegisterEmission.lower f.toGenericOptions (12 * site) op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options) (bank : Bank)
    (i : IA64Tcg.Slot) (site : Nat) (op : LinearOp) :
    cLower host f bank i site op = lower f bank i site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, bodyPublication, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (bank : Bank)
    (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f bank i) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (NativeRegisterEmission.cI24Slot i flags stop))

def slot (f : Options) (flags : Flags) (bank : Bank) (i : IA64Tcg.Slot) (stop : Bool) :
    Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f bank i) 0
    (NativeRegisterEmission.linear 0x28e000000000 (NativeRegisterEmission.i24SlotIR i flags stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (bank : Bank)
    (i : IA64Tcg.Slot) (stop : Bool) : cSlot host f flags bank i stop = slot f flags bank i stop := by
  have lowered := funext (fun site => funext (lowerPublication host f bank i site))
  simp [cSlot, slot, NativeRegisterEmission.i24Slot_matches, lowered]
  rfl

private theorem lowerSupported (f : Options) (bank : Bank) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) (ok : NativeRegisterEmission.Supported op) :
    (lower f bank i site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (12 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (f : Options) (bank : Bank) (i : IA64Tcg.Slot)
    (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower f bank i) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f bank i site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f bank i site hd <;>
      cases t : NativeRegisterEmission.publish (lower f bank i) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

theorem slotTotal (f : Options) (flags : Flags) (bank : Bank) (i : IA64Tcg.Slot) (stop : Bool) :
    (slot f flags bank i stop).isSome = true := by
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  exact NativeRegisterEmission.supportedSlot _ _ _ op (List.fst_mem_of_mem_zipIdx item) atOp raw selected

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (bank : Bank)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := decode bank low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags bank (IA64Add.projectedADD wire) (cStop (templateBits low) index)
  else none

def Contract (bank : Bank) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags bank low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format bank) low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags bank (rawOperands (slotBits low high index) ip index)
      (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (encoding bank low high index → actual.isSome = true)

theorem bundlePublication (bank : Bank) : Contract bank := by
  intro host f flags low high ip index
  obtain ⟨equalWire, present⟩ := decodeContract bank low high ip index
  rw [← equalWire]
  by_cases admitted : encoding bank low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : IA64Add.projectedADD (decode bank low high ip index) =
        rawOperands (slotBits low high index) ip index := by
      rw [equalWire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands, slotPublication, slotTotal, and_self, implies_true]
  · have dead : (decode bank low high ip index).getLsbD 394 = false := by
      cases live : (decode bank low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

theorem ibrPublication : Contract .ibr := bundlePublication .ibr
theorem dbrPublication : Contract .dbr := bundlePublication .dbr
theorem pmcPublication : Contract .pmc := bundlePublication .pmc
theorem pmdPublication : Contract .pmd := bundlePublication .pmd

def cPkrExitRequest (previous : Bool) (flags : Flags) (qp : Fin 64) : Bool :=
  let current := NativeRegisterEmission.cFact flags.zero flags.one qp
  if current.isNone || current == some true then true else previous

def pkrExitRequest (previous : Bool) (flags : Flags) (qp : Fin 64) : Bool :=
  previous || NativeRegisterEmission.specFact flags.zero flags.one qp != some false

theorem pkrExitRequestPublication (previous : Bool) (flags : Flags) (qp : Fin 64) :
    cPkrExitRequest previous flags qp = pkrExitRequest previous flags qp := by
  rw [cPkrExitRequest, NativeRegisterEmission.cachedQualifier_matches]
  cases fact : NativeRegisterEmission.specFact flags.zero flags.one qp with
  | none => simp [pkrExitRequest, fact]
  | some value => cases value <;> simp [pkrExitRequest, fact]

theorem pkrPublication : (∀ keyBits, Contract (.pkr keyBits)) ∧
    (∀ previous flags qp, cPkrExitRequest previous flags qp = pkrExitRequest previous flags qp) :=
  ⟨fun keyBits => bundlePublication (.pkr keyBits), pkrExitRequestPublication⟩

end SystemRegisterWriteEmission
