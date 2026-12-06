/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace ApplicationRegisterWriteEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Flags GenericIR LinearOp)
open NativeTransferEmission (Options checkNaT grSource grReference)
open IA64GenericBookkeeping (TcgValue)
open IA64GenericTail (Abi Ref Operand Operation)
open ControlRegisterReadEmission (number)
open ApplicationRegisterReadEmission (cSimple simple)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384

inductive Kind where | reg | immediate
  deriving DecidableEq

def format : Kind → Form
  | .reg => .iMisc .toAr
  | .immediate => .iMisc .immediateAr

def decode : Kind → Word → Word → Word → BitVec 2 → Observation
  | .reg => bundleMOV_GRAR
  | .immediate => bundleMOV_IMMAR

theorem decodeContract (k : Kind) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) (decode k) := by
  cases k
  · exact MOV_GRAR_complete
  · exact MOV_IMMAR_complete

def iUnitEncoding (k : Kind) (i : IA64Tcg.Slot) : Bool :=
  match k with
  | .reg => ApplicationRegisterReadEmission.iUnitEncoding i
  | .immediate => i.raw.extractLsb' 27 6 != 0x28

def value (k : Kind) (i : IA64Tcg.Slot) : TcgValue NativeRegisterEmission.Label :=
  match k with
  | .reg => grSource i.dst
  | .immediate => .literal i.imm

def source (k : Kind) (i : IA64Tcg.Slot) : Ref :=
  match k with
  | .reg => grReference i.dst
  | .immediate => .i64 i.imm

def cWrite (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (r : BitVec 7) (input : Ref) : List Operation :=
  let wrapper := IA64HelperEmitters.compiled_write_ar host
  let handles := [Ref.env, .i32 (r.zeroExtend 32), input]
  let op := fun entry : IA64HelperEmitters.Operand =>
    Operand.mk entry.conversion (handles[entry.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map op).toList
    (wrapper.inputs.map op) wrapper.metadata

def write (abi : Abi) (site : Nat) (r : BitVec 7) (input : Ref) : List Operation :=
  IA64GenericTail.appendCall abi site []
    [⟨.ptr, .env⟩, ⟨.i32, .i32 (r.zeroExtend 32)⟩, ⟨.i64, input⟩]
    ⟨"helper_info_write_ar", "helper_write_ar",
      "void (CPUArchState *, uint32_t, uint64_t)", "write_ar", 2224, 0⟩

theorem writePublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (r : BitVec 7) (v : Ref) : cWrite host abi site r v = write abi site r v := by
  cases host <;> simp only [cWrite, IA64GenericTail.callPublication] <;> rfl

def arithmeticStore (f : Options) (site : Nat) (r : BitVec 7)
    (v : TcgValue NativeRegisterEmission.Label) : List GenericIR :=
  if r = 66 then
    let temp := TcgValue.systemIndex64 site
    (if f.extract 0 6 then [.extractI64 temp v 0 6] else [.andI64 temp v (.literal 0x3f)]) ++
      [.stI64 temp (.applicationRegister r)]
  else [.stI64 v (.applicationRegister r)]

def early (k : Kind) (r : BitVec 7) : Bool :=
  decide (k = .reg) && (decide (r = 18#7) || decide (r = 19#7))

def cLate (k : Kind) (r : BitVec 7) : Bool :=
  !early k r && (if cSimple r then decide (r = 40#7 ∨ r = 64#7)
    else SystemRegisterGuards.cARValidate true r)

def late (k : Kind) (r : BitVec 7) : Bool :=
  !early k r && SystemRegisterGuards.arValidate true r

theorem latePublication (k : Kind) (r : BitVec 7) : cLate k r = late k r := by
  rw [cLate, late, SystemRegisterGuards.arValidationPublication]
  have same : (if cSimple r then decide (r = 40#7 ∨ r = 64#7)
    else SystemRegisterGuards.arValidate true r) = SystemRegisterGuards.arValidate true r := by
    unfold cSimple SystemRegisterGuards.arValidate
    bv_decide
  rw [same]

def emitBody (issue : Nat → IA64GenericTail.Helper → List GenericIR)
    (f : Options) (site : Nat) (k : Kind) (i : IA64Tcg.Slot) (reserved direct checksLate : Bool)
    (nat : Option Bool) (validate : Nat → List Operation) (writeCall : List Operation) : List GenericIR :=
  let r := number i
  if reserved then NativeTransferEmission.illegal issue site i
  else
    (if early k r then (validate (site + 1)).map .generic else []) ++
      (if k = .reg then checkNaT issue (site + 2) i nat else []) ++
      (if checksLate then (validate (site + 3)).map .generic else []) ++
      (if direct then arithmeticStore f (site + 4) r (value k i) else writeCall.map .generic)

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (k : Kind) (i : IA64Tcg.Slot) : List GenericIR :=
  let r := number i
  emitBody (NativeTransferEmission.cHelper host f) f site k i
    (SystemRegisterGuards.cARReserved (iUnitEncoding k i) true false r)
    (cSimple r) (cLate k r) (NativeTransferEmission.cKnownNat f i.dst)
    (fun pos => SystemRegisterGuards.cValidation host f.abi pos .ar r true (source k i)
      i.ip i.raw (BitVec.ofNat 32 i.ri.val))
    (cWrite host f.abi (site + 4) r (source k i))

def body (f : Options) (site : Nat) (k : Kind) (i : IA64Tcg.Slot) : List GenericIR :=
  let r := number i
  emitBody (NativeTransferEmission.helper f) f site k i
    (!SystemRegisterGuards.arAllowed (iUnitEncoding k i) true false r)
    (simple r) (late k r) (NativeTransferEmission.knownNat f i.dst)
    (fun pos => SystemRegisterGuards.validation f.abi pos .ar r true (source k i)
      i.ip i.raw (BitVec.ofNat 32 i.ri.val))
    (write f.abi (site + 4) r (source k i))

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (k : Kind) (i : IA64Tcg.Slot) : cBody host f site k i = body f site k i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, body, issue, SystemRegisterGuards.arGuardPublication, latePublication,
    ApplicationRegisterReadEmission.simplePublication, writePublication,
    SystemRegisterGuards.validationPublication, NativeTransferEmission.knownNat_matches]

def cTerminal (flags : Flags) (k : Kind) (i : IA64Tcg.Slot) : Bool :=
  SystemRegisterGuards.cARReserved (iUnitEncoding k i) true false (number i) && VirtualSwitchEmission.cTerminal flags i

def terminal (flags : Flags) (k : Kind) (i : IA64Tcg.Slot) : Bool :=
  !SystemRegisterGuards.arAllowed (iUnitEncoding k i) true false (number i) && VirtualSwitchEmission.terminal flags i

theorem terminalPublication (flags : Flags) (k : Kind) (i : IA64Tcg.Slot) :
    cTerminal flags k i = terminal flags k i := by
  simp [cTerminal, terminal, SystemRegisterGuards.arGuardPublication, VirtualSwitchEmission.terminalPublication]

def cLower (host : IA64HelperEmitters.Host) (f : Options) (k : Kind) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody host f (12 * site) k i)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (12 * site) op

def lower (f : Options) (k : Kind) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (body f (12 * site) k i)
  | _ => NativeRegisterEmission.lower f.toGenericOptions (12 * site) op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options)
    (k : Kind) (i : IA64Tcg.Slot) (site : Nat) (op : LinearOp) :
    cLower host f k i site op = lower f k i site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, bodyPublication host f _ k i, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (k : Kind) (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f k i) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (if cTerminal flags k i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.cI24Slot i flags stop))

def slot (f : Options) (flags : Flags) (k : Kind) (i : IA64Tcg.Slot) (stop : Bool) :
    Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f k i) 0
    (NativeRegisterEmission.linear 0x28e000000000 (if terminal flags k i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.i24SlotIR i flags stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (k : Kind) (i : IA64Tcg.Slot) (stop : Bool) : cSlot host f flags k i stop = slot f flags k i stop := by
  have lowered := funext (fun site => funext (fun op => lowerPublication host f k i site op))
  simp [cSlot, slot, NativeRegisterEmission.i24Slot_matches, terminalPublication flags k i, lowered]
  rfl

private theorem lowerSupported (f : Options) (k : Kind) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) (ok : NativeRegisterEmission.Supported op) :
    (lower f k i site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (12 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (f : Options) (k : Kind) (i : IA64Tcg.Slot)
    (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower f k i) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f k i site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f k i site hd <;>
      cases t : NativeRegisterEmission.publish (lower f k i) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

theorem slotTotal (f : Options) (flags : Flags) (k : Kind) (i : IA64Tcg.Slot) (stop : Bool) :
    (slot f flags k i stop).isSome = true := by
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  have fromInternal := List.fst_mem_of_mem_zipIdx item
  by_cases ends : terminal flags k i
  · have supported : NativeRegisterEmission.SupportedOps (UserMaskImmediateEmission.faultPrefix i flags) := by
      intro before occurs atCode rawOp lowered
      simp only [UserMaskImmediateEmission.faultPrefix, List.mem_append, List.mem_cons, List.not_mem_nil, or_false,
        List.mem_singleton] at occurs
      rcases occurs with ((rfl | rfl) | captures) | rfl
      · exact NativeRegisterEmission.knownSupported _ _ atCode [] rawOp lowered
      · exact NativeRegisterEmission.debugSupported _ _ _ atCode [] rawOp lowered
      · cases saving : flags.context.trackSuppression <;> simp [saving] at captures
        subst before
        simp [NativeRegisterEmission.linearOne] at lowered
        subst rawOp
        intro opts site
        rfl
      · simp [NativeRegisterEmission.linearOne] at lowered
        subst rawOp
        intro opts site
        rfl
    rw [if_pos ends] at fromInternal
    exact supported op fromInternal atOp raw selected
  · rw [if_neg ends] at fromInternal
    exact NativeRegisterEmission.supportedSlot _ _ _ op fromInternal atOp raw selected


def decoded (k : Kind) (wire : Observation) : IA64Tcg.Slot :=
  {IA64Add.projectedADD wire with imm := if k = .immediate then wire.extractLsb' 82 64 else 0}

def rawOperands (k : Kind) (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  ⟨(if k = .reg then (raw.extractLsb' 13 7).toFin else 0), (raw.extractLsb' 20 7).toFin,
    0, (raw.extractLsb' 0 6).toFin, (if k = .immediate then imm8 raw else 0), ip,
    Fin.ofNat' 3 index.toNat, raw.zeroExtend 64, false, false, false, false⟩

theorem recordPublication (k : Kind) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) : decoded k (aRecord (format k) u raw ip (index.zeroExtend 8)) =
      rawOperands k raw ip index := by
  let dest := if k = .reg then reg raw 13 7 else 0#8
  let tail := aRecordTail (format k) raw
  have packedRecord : aRecord (format k) u raw ip (index.zeroExtend 8) =
      1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
      reg raw 0 6 ++ dest ++ reg raw 20 7 ++ 0#8 ++ tail := by cases k <;> rfl
  have recordFields (t : BitVec 194) (d : BitVec 8) :
      let wire := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
        reg raw 0 6 ++ d ++ reg raw 20 7 ++ 0#8 ++ t
      wire.extractLsb' 210 7 = d.extractLsb' 0 7 ∧
      wire.extractLsb' 202 7 = raw.extractLsb' 20 7 ∧ wire.extractLsb' 194 7 = 0 ∧
      wire.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧ wire.extractLsb' 234 64 = ip ∧
      wire.extractLsb' 226 2 = index ∧ wire.extractLsb' 298 64 = raw.zeroExtend 64 ∧
      wire.extractLsb' 82 64 = t.extractLsb' 82 64 := by
    dsimp only [reg]
    bv_decide
  have num : dest.extractLsb' 0 7 = if k = .reg then raw.extractLsb' 13 7 else 0 := by
    cases k <;> simp [dest, reg] <;> bv_decide
  have imm : k = .immediate → tail.extractLsb' 82 64 = imm8 raw := by
    intro selected
    subst k
    simp only [tail, format, aRecordTail, aImm, iMiscImm]
    generalize imm8 raw = immediate
    bv_decide
  rw [packedRecord]
  dsimp only [decoded, IA64Add.projectedADD, rawOperands, IA64Add.wireRI]
  rcases recordFields tail dest with ⟨r1, r2, r3, qp, loc, ri, bits, immediate⟩
  rw [r1, r2, r3, qp, loc, ri, bits, immediate, num]
  cases k <;> simp_all

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (k : Kind)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := decode k low high ip index
  if wire.getLsbD 394 then cSlot host f flags k (decoded k wire) (cStop (templateBits low) index)
  else none

def Contract (k : Kind) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags k low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags k (rawOperands k (slotBits low high index) ip index)
      (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (format k) low high index → actual.isSome = true)

theorem bundlePublication (k : Kind) : Contract k := by
  intro host f flags low high ip index
  obtain ⟨wire, present⟩ := decodeContract k low high ip index
  rw [← wire]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format k) low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : decoded k (decode k low high ip index) =
        rawOperands k (slotBits low high index) ip index := by
      rw [wire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands]
    rw [slotPublication]
    exact ⟨rfl, fun _ => slotTotal _ _ _ _ _⟩
  · have dead : (decode k low high ip index).getLsbD 394 = false := by
      cases live : (decode k low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

theorem registerPublication : Contract .reg := bundlePublication .reg

theorem immediatePublication : Contract .immediate := bundlePublication .immediate

end ApplicationRegisterWriteEmission
