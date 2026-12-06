/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace ApplicationRegisterReadEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Flags GenericIR LinearOp)
open NativeTransferEmission (Options checkFrame writeReadResult)
open IA64GenericTail (Abi Ref Operand Operation)
open ControlRegisterReadEmission (number)
open SystemRegisterGuards (cARReserved arAllowed cARValidate arValidate)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384

def iUnitEncoding (i : IA64Tcg.Slot) : Bool := i.raw.extractLsb' 37 4 != 1

def cSimple (r : BitVec 7) : Bool :=
  decide (r = 32#7 ∨ r = 36#7 ∨ r = 40#7 ∨ r = 64#7 ∨ r = 65#7 ∨ r = 66#7)

def simple (r : BitVec 7) : Bool :=
  (decide (r = 32#7) || decide (r = 36#7) || decide (r = 40#7)) || (64 ≤ r && r ≤ 66)

theorem simplePublication (r : BitVec 7) : cSimple r = simple r := by
  unfold cSimple simple
  bv_decide

def cRead (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (r : BitVec 7) : List Operation :=
  let wrapper := if r = 44 then IA64HelperEmitters.compiled_itc_read host
    else IA64HelperEmitters.compiled_read_ar host
  let handles := [Ref.systemRead site, .env, .i32 (r.zeroExtend 32)]
  let op := fun entry : IA64HelperEmitters.Operand =>
    Operand.mk entry.conversion (handles[entry.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map op).toList
    (wrapper.inputs.map op) wrapper.metadata

def read (abi : Abi) (site : Nat) (r : BitVec 7) : List Operation :=
  if r = 44 then IA64GenericTail.appendCall abi site [⟨.i64, .systemRead site⟩]
    [⟨.ptr, .env⟩]
    ⟨"helper_info_itc_read", "helper_itc_read", "uint64_t (CPUArchState *)", "itc_read", 52, 1⟩
  else IA64GenericTail.appendCall abi site [⟨.i64, .systemRead site⟩]
    [⟨.ptr, .env⟩, ⟨.i32, .i32 (r.zeroExtend 32)⟩]
    ⟨"helper_info_read_ar", "helper_read_ar", "uint64_t (CPUArchState *, uint32_t)", "read_ar", 180, 1⟩

theorem readPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (r : BitVec 7) : cRead host abi site r = read abi site r := by
  cases host <;> by_cases itc : r = 44 <;>
    simp only [cRead, read, itc, if_true, if_false, IA64GenericTail.callPublication] <;> rfl

def emitRead (f : Options) (site : Nat) (i : IA64Tcg.Slot) (direct : Bool)
    (request : List Operation) (known : Option Bool) (dirty clear : List GenericIR) : List GenericIR :=
  if i.dst = 0 then [] else
    (if direct then [.ldI64 (.systemRead site) (.applicationRegister (number i))]
     else request.map .generic) ++
    writeReadResult f i (.systemRead site) known dirty clear

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (i : IA64Tcg.Slot) : List GenericIR :=
  let issue := NativeTransferEmission.cHelper host f
  let r := number i
  if cARReserved (iUnitEncoding i) false false r then NativeTransferEmission.illegal issue site i
  else
    checkFrame issue f site i ++
      (if !cSimple r && cARValidate false r then
        (SystemRegisterGuards.cValidation host f.abi (site + 1) .ar r
          false (.i64 0) i.ip i.raw (BitVec.ofNat 32 i.ri.val)).map .generic else []) ++
      emitRead f (site + 2) i (cSimple r) (cRead host f.abi (site + 2) r)
        (NativeTransferEmission.cKnownNat f i.dst) (NativeTransferEmission.cDirty f i.dst)
        (NativeTransferEmission.cNatClear f i.dst)

def body (f : Options) (site : Nat) (i : IA64Tcg.Slot) : List GenericIR :=
  let issue := NativeTransferEmission.helper f
  let r := number i
  if !arAllowed (iUnitEncoding i) false false r then NativeTransferEmission.illegal issue site i
  else
    checkFrame issue f site i ++
      (if arValidate false r then
        (SystemRegisterGuards.validation f.abi (site + 1) .ar r
          false (.i64 0) i.ip i.raw (BitVec.ofNat 32 i.ri.val)).map .generic else []) ++
      emitRead f (site + 2) i (simple r) (read f.abi (site + 2) r)
        (NativeTransferEmission.knownNat f i.dst) (NativeTransferEmission.specDirty f i.dst)
        (NativeTransferEmission.specNatClear f i.dst)

theorem simpleRequiresNoReadValidation (r : BitVec 7) :
    (!simple r && arValidate false r) = arValidate false r := by
  unfold simple arValidate
  bv_decide

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (i : IA64Tcg.Slot) : cBody host f site i = body f site i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, body, issue, SystemRegisterGuards.arGuardPublication, simplePublication,
    SystemRegisterGuards.arValidationPublication, SystemRegisterGuards.validationPublication,
    simpleRequiresNoReadValidation, readPublication, NativeTransferEmission.knownNat_matches,
    NativeTransferEmission.dirty_matches, NativeTransferEmission.clear_matches]

def cTerminal (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  cARReserved (iUnitEncoding i) false false (number i) && VirtualSwitchEmission.cTerminal flags i

def terminal (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  !arAllowed (iUnitEncoding i) false false (number i) && VirtualSwitchEmission.terminal flags i

theorem terminalPublication (flags : Flags) (i : IA64Tcg.Slot) :
    cTerminal flags i = terminal flags i := by
  simp [cTerminal, terminal, SystemRegisterGuards.arGuardPublication, VirtualSwitchEmission.terminalPublication]

def cLower (host : IA64HelperEmitters.Host) (f : Options) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody host f (12 * site) i)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (12 * site) op

def lower (f : Options) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (body f (12 * site) i)
  | _ => NativeRegisterEmission.lower f.toGenericOptions (12 * site) op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options)
    (i : IA64Tcg.Slot) (site : Nat) (op : LinearOp) :
    cLower host f i site op = lower f i site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, bodyPublication host f _ i, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f i) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (if cTerminal flags i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.cI24Slot i flags stop))

def slot (f : Options) (flags : Flags) (i : IA64Tcg.Slot) (stop : Bool) :
    Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f i) 0
    (NativeRegisterEmission.linear 0x28e000000000 (if terminal flags i then UserMaskImmediateEmission.faultPrefix i flags else NativeRegisterEmission.i24SlotIR i flags stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (i : IA64Tcg.Slot) (stop : Bool) : cSlot host f flags i stop = slot f flags i stop := by
  have lowered := funext (fun site => funext (fun op => lowerPublication host f i site op))
  simp [cSlot, slot, NativeRegisterEmission.i24Slot_matches, terminalPublication flags i, lowered]
  rfl

private theorem lowerSupported (f : Options) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) (ok : NativeRegisterEmission.Supported op) :
    (lower f i site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (12 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (f : Options) (i : IA64Tcg.Slot)
    (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower f i) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f i site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f i site hd <;>
      cases t : NativeRegisterEmission.publish (lower f i) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

theorem slotTotal (f : Options) (flags : Flags) (i : IA64Tcg.Slot) (stop : Bool) :
    (slot f flags i stop).isSome = true := by
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  have fromInternal := List.fst_mem_of_mem_zipIdx item
  by_cases ends : terminal flags i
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


def rawOperands (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  ⟨(raw.extractLsb' 6 7).toFin, (raw.extractLsb' 20 7).toFin, 0, (raw.extractLsb' 0 6).toFin,
    0, ip, Fin.ofNat' 3 index.toNat, raw.zeroExtend 64, false, false, false, false⟩

private theorem recordPublication (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    IA64Add.projectedADD (aRecord (.iMisc .fromAr) u raw ip (index.zeroExtend 8)) =
      rawOperands raw ip index := by
  have packedRecord : aRecord (.iMisc .fromAr) u raw ip (index.zeroExtend 8) =
      1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
      reg raw 0 6 ++ reg raw 6 7 ++ reg raw 20 7 ++ 0#8 ++
        aRecordTail (.iMisc .fromAr) raw := by rfl
  rw [packedRecord]
  dsimp only [IA64Add.projectedADD, IA64Add.wireRI, rawOperands]
  generalize aRecordTail (.iMisc .fromAr) raw = tail
  have fields :
      let wire := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
        reg raw 0 6 ++ reg raw 6 7 ++ reg raw 20 7 ++ 0#8 ++ tail
      wire.extractLsb' 210 7 = raw.extractLsb' 6 7 ∧
      wire.extractLsb' 202 7 = raw.extractLsb' 20 7 ∧ wire.extractLsb' 194 7 = 0 ∧
      wire.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧ wire.extractLsb' 234 64 = ip ∧
      wire.extractLsb' 226 2 = index ∧ wire.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp only [reg]
    bv_decide
  rcases fields with ⟨dst, selector, zero, qp, address, slot, bits⟩
  rw [dst, selector, zero, qp, address, slot, bits]
  rfl

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := bundleMOV_ARGR low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags (IA64Add.projectedADD wire) (cStop (templateBits low) index)
  else none

def Contract : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.iMisc .fromAr) low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags (rawOperands (slotBits low high index) ip index) (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.iMisc .fromAr) low high index → actual.isSome = true)

theorem bundlePublication : Contract := by
  intro host f flags low high ip index
  obtain ⟨wire, present⟩ := MOV_ARGR_complete low high ip index
  rw [← wire]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.iMisc .fromAr) low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : IA64Add.projectedADD (bundleMOV_ARGR low high ip index) =
        rawOperands (slotBits low high index) ip index := by
      rw [wire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands]
    rw [slotPublication]
    exact ⟨rfl, fun _ => slotTotal _ _ _ _⟩
  · have dead : (bundleMOV_ARGR low high ip index).getLsbD 394 = false := by
      cases live : (bundleMOV_ARGR low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

end ApplicationRegisterReadEmission
