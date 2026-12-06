/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace ControlRegisterWriteEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Flags GenericIR Label LinearOp)
open NativeTransferEmission (Options checkPrivilege checkNaT grSource grReference)
open IA64GenericTail (Abi Ref Operand Operation)
open ControlRegisterReadEmission (number checkIC)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384

def cWrite (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (r : BitVec 7) : List Operation :=
  let wrapper := IA64HelperEmitters.compiled_write_cr host
  let handles := [Ref.env, .i32 (r.zeroExtend 32), .systemRead site]
  let op := fun entry : IA64HelperEmitters.Operand =>
    Operand.mk entry.conversion (handles[entry.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map op).toList
    (wrapper.inputs.map op) wrapper.metadata

def write (abi : Abi) (site : Nat) (r : BitVec 7) : List Operation :=
  IA64GenericTail.appendCall abi site []
    [⟨.ptr, .env⟩, ⟨.i32, .i32 (r.zeroExtend 32)⟩, ⟨.i64, .systemRead site⟩]
    ⟨"helper_info_write_cr", "helper_write_cr",
      "void (CPUArchState *, uint32_t, uint64_t)", "write_cr", 2224, 0⟩

theorem writePublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (r : BitVec 7) : cWrite host abi site r = write abi site r := by
  cases host <;> simp only [cWrite, IA64GenericTail.callPublication] <;> rfl

def cHelperWrite (r : BitVec 7) : Bool :=
  decide (r = 1#7 ∨ r = 2#7 ∨ r = 8#7 ∨ r = 64#7 ∨ r = 65#7 ∨ r = 66#7 ∨ r = 67#7 ∨
    r = 68#7 ∨ r = 69#7 ∨ r = 70#7 ∨ r = 71#7 ∨ r = 72#7 ∨ r = 74#7)

def helperWrite (r : BitVec 7) : Bool := (1 ≤ r && r ≤ 2) || decide (r = 8#7) ||
    (64 ≤ r && r ≤ 72) || decide (r = 74#7)

theorem helperSelector (r : BitVec 7) : cHelperWrite r = helperWrite r := by
  unfold cHelperWrite helperWrite
  bv_decide

def cForbidden (r : BitVec 7) : Bool :=
  SystemRegisterGuards.cCRReserved r || SystemRegisterGuards.cCRReadOnly r

def forbidden (r : BitVec 7) : Bool :=
  !SystemRegisterGuards.crAllocated r || decide (r = 65#7) || (68 ≤ r && r ≤ 71)

theorem forbiddenPublication (r : BitVec 7) : cForbidden r = forbidden r := by
  simp only [cForbidden, forbidden, SystemRegisterGuards.crGuardPublication,
    SystemRegisterGuards.crReadOnlyPublication, Bool.or_assoc]

theorem noLateReadOnlyFault (r : BitVec 7) (native : cForbidden r = false) :
    SystemRegisterGuards.cCRReadOnly r = false := by
  rw [cForbidden, Bool.or_eq_false_iff] at native
  exact native.2

def emitWrite (site : Nat) (r : BitVec 7) (throughHelper : Bool)
    (request : List Operation) : List GenericIR :=
  if r = 22 then [.stI64 (.systemRead site) (.controlRegister r), .stI64 (.systemRead site) .iipa]
  else if throughHelper then request.map .generic
  else [.stI64 (.systemRead site) (.controlRegister r)]

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (i : IA64Tcg.Slot) : List GenericIR :=
  let issue := NativeTransferEmission.cHelper host f
  let r := number i
  if cForbidden r then NativeTransferEmission.illegal issue site i
  else checkIC issue site i ++ checkPrivilege issue f (site + 1) i ++
      checkNaT issue (site + 2) i (NativeTransferEmission.cKnownNat f i.dst) ++
      (SystemRegisterGuards.cValidation host f.abi (site + 3) .cr r
        true (grReference i.dst) i.ip i.raw (BitVec.ofNat 32 i.ri.val)).map .generic ++
      emitWrite (site + 3) r (cHelperWrite r) (cWrite host f.abi (site + 3) r)

def body (f : Options) (site : Nat) (i : IA64Tcg.Slot) : List GenericIR :=
  let issue := NativeTransferEmission.helper f
  let r := number i
  if forbidden r then NativeTransferEmission.illegal issue site i
  else checkIC issue site i ++ checkPrivilege issue f (site + 1) i ++
      checkNaT issue (site + 2) i (NativeTransferEmission.knownNat f i.dst) ++
      (SystemRegisterGuards.validation f.abi (site + 3) .cr r
        true (grReference i.dst) i.ip i.raw (BitVec.ofNat 32 i.ri.val)).map .generic ++
      emitWrite (site + 3) r (helperWrite r) (write f.abi (site + 3) r)

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (i : IA64Tcg.Slot) : cBody host f site i = body f site i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  simp [cBody, body, issue, forbiddenPublication, helperSelector, writePublication,
    SystemRegisterGuards.validationPublication, NativeTransferEmission.knownNat_matches]

def cTerminal (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  cForbidden (number i) && VirtualSwitchEmission.cTerminal flags i

def terminal (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  forbidden (number i) && VirtualSwitchEmission.terminal flags i

theorem terminalPublication (flags : Flags) (i : IA64Tcg.Slot) :
    cTerminal flags i = terminal flags i := by
  simp [cTerminal, terminal, forbiddenPublication, VirtualSwitchEmission.terminalPublication]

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
  ⟨(raw.extractLsb' 13 7).toFin, (raw.extractLsb' 20 7).toFin, 0, (raw.extractLsb' 0 6).toFin,
    0, ip, Fin.ofNat' 3 index.toNat, raw.zeroExtend 64, false, false, false, false⟩

private theorem recordPublication (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    IA64Add.projectedADD (aRecord (.mSystem 1 44 .toControl) u raw ip (index.zeroExtend 8)) =
      rawOperands raw ip index := by
  have packedRecord : aRecord (.mSystem 1 44 .toControl) u raw ip (index.zeroExtend 8) =
      1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
      reg raw 0 6 ++ reg raw 13 7 ++ reg raw 20 7 ++ 0#8 ++
        aRecordTail (.mSystem 1 44 .toControl) raw := by rfl
  rw [packedRecord]
  dsimp only [IA64Add.projectedADD, IA64Add.wireRI, rawOperands]
  generalize aRecordTail (.mSystem 1 44 .toControl) raw = tail
  have fields :
      let wire := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
        reg raw 0 6 ++ reg raw 13 7 ++ reg raw 20 7 ++ 0#8 ++ tail
      wire.extractLsb' 210 7 = raw.extractLsb' 13 7 ∧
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
  let wire := bundleMOV_GRCR low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags (IA64Add.projectedADD wire) (cStop (templateBits low) index)
  else none

def Contract : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.mSystem 1 44 .toControl) low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags (rawOperands (slotBits low high index) ip index) (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (.mSystem 1 44 .toControl) low high index → actual.isSome = true)

theorem bundlePublication : Contract := by
  intro host f flags low high ip index
  obtain ⟨wire, present⟩ := MOV_GRCR_complete low high ip index
  rw [← wire]
  by_cases admitted : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.mSystem 1 44 .toControl) low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : IA64Add.projectedADD (bundleMOV_GRCR low high ip index) =
        rawOperands (slotBits low high index) ip index := by
      rw [wire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands]
    rw [slotPublication]
    exact ⟨rfl, fun _ => slotTotal _ _ _ _⟩
  · have dead : (bundleMOV_GRCR low high ip index).getLsbD 394 = false := by
      cases live : (bundleMOV_GRCR low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

def cExitRequest (previous : Bool) (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  if cForbidden (number i) || !SystemRegisterGuards.cCRExit (number i) then previous
  else SystemRegisterWriteEmission.cPkrExitRequest previous flags i.qp

def exitRequest (previous : Bool) (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  if forbidden (number i) || !SystemRegisterGuards.cCRExit (number i) then previous
  else SystemRegisterWriteEmission.pkrExitRequest previous flags i.qp

theorem exitPublication (previous : Bool) (flags : Flags) (i : IA64Tcg.Slot) :
    cExitRequest previous flags i = exitRequest previous flags i := by
  simp [cExitRequest, exitRequest, forbiddenPublication,
    SystemRegisterWriteEmission.pkrExitRequestPublication]


end ControlRegisterWriteEmission
