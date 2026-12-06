/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace SystemRegisterReadEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Label Flags GenericIR LinearOp)
open NativeTransferEmission (Options cHelper helper checkFrame checkPrivilege checkVirtualization
  checkNaT grSource grReference knownNat cKnownNat cDirty specDirty cNatClear specNatClear
  writeReadResult)
open IA64GenericBookkeeping (TcgValue andIR moveIR)
open IA64GenericTail (Abi Ref Operand Operation)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

inductive Bank where
  | cpuid | pkr | ibr | dbr | pmc | pmd
  deriving DecidableEq

def format : Bank → Form
  | .cpuid => .mSystem 1 23 .fromIndexed
  | .pkr => .mSystem 1 19 .fromIndexed
  | .ibr => .mSystem 1 18 .fromIndexed
  | .dbr => .mSystem 1 17 .fromIndexed
  | .pmc => .mSystem 1 20 .fromIndexed
  | .pmd => .mSystem 1 21 .fromIndexed

def decode : Bank → Word → Word → Word → BitVec 2 → Observation
  | .cpuid => bundleMOV_CPUID_INDEXED
  | .pkr => bundleMOV_PKRGR_INDEXED
  | .ibr => bundleMOV_IBRGR_INDEXED
  | .dbr => bundleMOV_DBRGR_INDEXED
  | .pmc => bundleMOV_PMCGR_INDEXED
  | .pmd => bundleMOV_PMDGR_INDEXED

def encoding (bank : Bank) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format bank) low high index

theorem decodeContract (bank : Bank) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format bank) (decode bank) := by
  cases bank
  · exact MOV_CPUID_INDEXED_complete
  · exact MOV_PKRGR_INDEXED_complete
  · exact MOV_IBRGR_INDEXED_complete
  · exact MOV_DBRGR_INDEXED_complete
  · exact MOV_PMCGR_INDEXED_complete
  · exact MOV_PMDGR_INDEXED_complete

def rawOperands (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  ⟨(raw.extractLsb' 6 7).toFin, 0, (raw.extractLsb' 20 7).toFin, (raw.extractLsb' 0 6).toFin,
    0, ip, Fin.ofNat' 3 index.toNat, raw.zeroExtend 64, false, false, false, false⟩

private def indexedRecord (bank : Bank) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) : Observation :=
  1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
    reg raw 0 6 ++ reg raw 6 7 ++ 0#8 ++ reg raw 20 7 ++ aRecordTail (format bank) raw

theorem recordPublication (bank : Bank) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) :
    IA64Add.projectedADD (aRecord (format bank) u raw ip (index.zeroExtend 8)) =
      rawOperands raw ip index := by
  have same : aRecord (format bank) u raw ip (index.zeroExtend 8) =
      indexedRecord bank u raw ip index := by cases bank <;> rfl
  rw [same]
  dsimp only [indexedRecord, IA64Add.projectedADD, rawOperands, IA64Add.wireRI]
  generalize aRecordTail (format bank) raw = tail
  have fields :
      let w := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
        reg raw 0 6 ++ reg raw 6 7 ++ 0#8 ++ reg raw 20 7 ++ tail
      w.extractLsb' 210 7 = raw.extractLsb' 6 7 ∧ w.extractLsb' 202 7 = 0 ∧
      w.extractLsb' 194 7 = raw.extractLsb' 20 7 ∧ w.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧
      w.extractLsb' 234 64 = ip ∧ w.extractLsb' 226 2 = index ∧
      w.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp only [reg]
    bv_decide
  rcases fields with ⟨dst, zero, r3, qp, loc, ri, bits⟩
  rw [dst, zero, r3, qp, loc, ri, bits]
  rfl

def privileged : Bank → Bool
  | .cpuid | .pmd => false
  | _ => true

def virtualization : Bank → Bool
  | .pmd => false
  | _ => true

def narrow : Bank → Bool
  | .ibr | .dbr => true
  | _ => false

def cLimit : Bank → Option Word
  | .cpuid => some 5
  | .pkr => some @PKR@
  | .ibr => some @IBR@
  | .dbr => some @DBR@
  | .pmc | .pmd => none

def limit : Bank → Option Word
  | .cpuid => some 5
  | .pkr => some 16
  | .ibr | .dbr => some 8
  | .pmc | .pmd => none

theorem limitPublication (bank : Bank) : cLimit bank = limit bank := by
  cases bank <;> rfl

def cReader (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (bank : Bank)
    (i : IA64Tcg.Slot) : List Operation :=
  let wrapper := match bank with
    | .cpuid => IA64HelperEmitters.compiled_read_cpuid host
    | .pkr => IA64HelperEmitters.compiled_mov_pkrgr_indexed_read host
    | .ibr => IA64HelperEmitters.compiled_read_ibr host
    | .dbr => IA64HelperEmitters.compiled_read_dbr host
    | .pmc => IA64HelperEmitters.compiled_read_pmc_indexed host
    | .pmd => IA64HelperEmitters.compiled_read_pmd_checked host
  let index := if narrow bank then Ref.systemIndex32 site else grReference i.r3
  let handles := [Ref.systemRead site, .env, index, .i64 i.ip, .i64 i.raw,
    .i32 (BitVec.ofNat 32 i.ri.val)]
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map operand).toList
    (wrapper.inputs.map operand) wrapper.metadata

def reader (abi : Abi) (site : Nat) (bank : Bank) (i : IA64Tcg.Slot) : List Operation :=
  let symbol := match bank with
    | .cpuid => "read_cpuid"
    | .pkr => "mov_pkrgr_indexed_read"
    | .ibr => "read_ibr"
    | .dbr => "read_dbr"
    | .pmc => "read_pmc_indexed"
    | .pmd => "read_pmd_checked"
  let index := if narrow bank then Operand.mk .i32 (.systemIndex32 site)
    else Operand.mk .i64 (grReference i.r3)
  let reporting := if bank = .pmd then
    [Operand.mk .i64 (.i64 i.ip), ⟨.i64, .i64 i.raw⟩, ⟨.i32, .i32 (BitVec.ofNat 32 i.ri.val)⟩]
    else []
  let signature := if bank = .pmd then "uint64_t (CPUArchState *, uint64_t, uint64_t, uint64_t, uint32_t)"
    else if narrow bank then "uint64_t (CPUArchState *, uint32_t)"
    else "uint64_t (CPUArchState *, uint64_t)"
  let typemask := if bank = .pmd then 84276 else if narrow bank then 180 else 308
  let flags := if bank = .pmd then 0 else 5
  IA64GenericTail.appendCall abi site [⟨.i64, .systemRead site⟩] ([⟨.ptr, .env⟩, index] ++ reporting)
    ⟨"helper_info_" ++ symbol, "helper_" ++ symbol, signature, symbol, typemask, flags⟩

theorem readerPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (bank : Bank) (i : IA64Tcg.Slot) : cReader host abi site bank i = reader abi site bank i := by
  cases host <;> cases bank <;> simp only [cReader, IA64GenericTail.callPublication] <;> rfl

def indexGuard (cIndex : Bool)
    (issue : Nat → IA64GenericTail.Helper → List GenericIR) (f : Options)
    (site : Nat) (bank : Bank) (i : IA64Tcg.Slot) : List GenericIR :=
  let width := if cIndex then cLimit bank else limit bank
  match width with
  | none => []
  | some bound =>
    let low8 : TcgValue Label := .guard .indexGood
    let source := grSource i.r3
    let mask := if f.extract 0 8 then [.extractI64 low8 source 0 8] else andIR low8 source 0xff
    let fault := if cIndex then @RESERVED@ else 27
    mask ++ [.brcondLtuI64 low8 bound .indexGood, .stI64 (.literal 0x30) .isr] ++
      moveIR .ip (.literal i.ip) ++
      issue site (.raiseException fault i.ip i.raw (BitVec.ofNat 32 i.ri.val)) ++ [.setLabel .indexGood]

def buildBody (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (call : Nat → List Operation) (cIndex : Bool) (f : Options) (site : Nat) (bank : Bank)
    (i : IA64Tcg.Slot) (indexNat resultNat : Option Bool) (dirty clear : List GenericIR) :
    List GenericIR :=
  let callSite := site + 5
  let cast := if narrow bank then
    moveIR (.systemIndex64 callSite) (grSource i.r3) ++
      [.extrlI64I32 (.systemIndex32 callSite) (.systemIndex64 callSite)]
    else []
  checkFrame issue f site i ++
    (if privileged bank then checkPrivilege issue f (site + 1) i else []) ++
    checkNaT issue (site + 2) {i with dst := i.r3} indexNat ++
    indexGuard cIndex issue f (site + 3) bank i ++
    (if virtualization bank then checkVirtualization issue f (site + 4) i else []) ++
    cast ++ (call callSite).map .generic ++
    writeReadResult f i (.systemRead callSite) resultNat dirty clear

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat) (bank : Bank)
    (i : IA64Tcg.Slot) : List GenericIR :=
  buildBody (cHelper host f) (fun pos => cReader host f.abi pos bank i) true f site bank i
    (cKnownNat f i.r3) (cKnownNat f i.dst) (cDirty f i.dst) (cNatClear f i.dst)

def body (f : Options) (site : Nat) (bank : Bank) (i : IA64Tcg.Slot) : List GenericIR :=
  buildBody (helper f) (fun pos => reader f.abi pos bank i) false f site bank i
    (knownNat f i.r3) (knownNat f i.dst) (specDirty f i.dst) (specNatClear f i.dst)

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (bank : Bank) (i : IA64Tcg.Slot) : cBody host f site bank i = body f site bank i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, body, buildBody, indexGuard, issue, readerPublication, limitPublication,
    NativeTransferEmission.knownNat_matches, NativeTransferEmission.dirty_matches,
    NativeTransferEmission.clear_matches]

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

theorem cpuidPublication : Contract .cpuid := bundlePublication .cpuid
theorem pkrPublication : Contract .pkr := bundlePublication .pkr
theorem ibrPublication : Contract .ibr := bundlePublication .ibr
theorem dbrPublication : Contract .dbr := bundlePublication .dbr
theorem pmcPublication : Contract .pmc := bundlePublication .pmc
theorem pmdPublication : Contract .pmd := bundlePublication .pmd

end SystemRegisterReadEmission
