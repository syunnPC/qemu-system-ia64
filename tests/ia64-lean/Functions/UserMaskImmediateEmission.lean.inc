/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace UserMaskImmediateEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Label Flags GenericIR LinearOp Op)
open NativeTransferEmission (Options cHelper helper)
open IA64GenericBookkeeping (TcgValue moveIR andIR orIR)
open IA64Slot (emitRI emitDebug)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384
set_option exponentiation.threshold 512

inductive Kind where
  | set | reset
  deriving DecidableEq

def format : Kind → Form
  | .set => .mSystem 0 4 .mask
  | .reset => .mSystem 0 5 .mask

def decode : Kind → Word → Word → Word → BitVec 2 → Observation
  | .set => bundleSUM_UM
  | .reset => bundleRUM

def encoding (kind : Kind) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) low high index

theorem decodeContract (kind : Kind) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) (decode kind) := by
  cases kind
  · exact SUM_UM_complete
  · exact RUM_complete

def rawMask (raw : Slot) : Word :=
  (raw.extractLsb' 36 1 ++ raw.extractLsb' 31 2 ++ raw.extractLsb' 6 21).zeroExtend 64

def rawOperands (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  {SystemRegisterReadEmission.rawOperands raw ip index with dst := 0, r3 := 0, imm := rawMask raw}

def projected (wire : Observation) : IA64Tcg.Slot :=
  {IA64Add.projectedADD wire with imm := wire.extractLsb' 82 64}

private def maskRecord (k : Kind) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) : Observation :=
  1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
    reg raw 0 6 ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++ aRecordTail (format k) raw

private def maskTail (mask : Word) : BitVec 194 :=
  (0 : BitVec 8) ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++
    (0 : BitVec 8) ++ (0 : BitVec 8) ++ mask ++ 0#32 ++ (0 : BitVec 32) ++
    0#1 ++ (0 : BitVec 1) ++ (0 : BitVec 1) ++ (0 : BitVec 1) ++ (0 : BitVec 1) ++
    (0 : BitVec 1) ++ (0 : BitVec 1) ++ (0 : BitVec 1) ++ (0 : BitVec 4) ++
    0#4 ++ 1#1 ++ 0#1

theorem recordPublication (k : Kind) (u : UnitCode) (raw : Slot) (ip : Word)
    (index : BitVec 2) :
    projected (aRecord (format k) u raw ip (index.zeroExtend 8)) = rawOperands raw ip index := by
  have padded : aRecord (format k) u raw ip (index.zeroExtend 8) = maskRecord k u raw ip index := by
    cases k <;> rfl
  rw [padded]
  dsimp only [maskRecord, projected, IA64Add.projectedADD, rawOperands,
    SystemRegisterReadEmission.rawOperands, IA64Add.wireRI]
  have tail : aRecordTail (format k) raw = maskTail (rawMask raw) := by
    cases k <;> rfl
  rw [tail]
  generalize rawMask raw = mask
  have fields :
      let w := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
        reg raw 0 6 ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++ maskTail mask
      w.extractLsb' 210 7 = 0 ∧ w.extractLsb' 202 7 = 0 ∧
      w.extractLsb' 194 7 = 0 ∧ w.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧
      w.extractLsb' 234 64 = ip ∧ w.extractLsb' 226 2 = index ∧
      w.extractLsb' 298 64 = raw.zeroExtend 64 ∧ w.extractLsb' 82 64 = mask := by
    dsimp only [reg, maskTail]
    bv_decide
  rcases fields with ⟨dst, r2, r3, qp, loc, ri, bits, immediate⟩
  rw [dst, r2, r3, qp, loc, ri, bits, immediate]
  rfl

def reserved (mask : Word) : Bool := (mask &&& (~~~0x3e : Word)) != 0

def cChanges (kind : Kind) (mask : Word) : List GenericIR :=
  let shared := mask &&& UserMaskWriteEmission.cMask
  if shared = 0 then [] else
    let value : TcgValue Label := .guard .immediateUserMask
    (match kind with
     | .set => orIR value .psr shared
     | .reset => andIR value .psr (~~~shared)) ++ UserMaskWriteEmission.cWriteUM value

def changes (kind : Kind) (mask : Word) : List GenericIR :=
  let shared := mask &&& 0x3e
  if shared = 0 then [] else
    let value : TcgValue Label := .guard .immediateUserMask
    (match kind with
     | .set => [.orI64 value .psr (.literal shared)]
     | .reset => [.andI64 value .psr (.literal (~~~shared))]) ++ UserMaskWriteEmission.writeUM value

theorem changesPublication (kind : Kind) (mask : Word) : cChanges kind mask = changes kind mask := by
  have noAll : (mask &&& 0x3e) ≠ -1 := by bv_decide
  by_cases empty : (mask &&& 0x3e) = (0 : Word)
  · simp only [cChanges, changes, UserMaskWriteEmission.cMask, empty, if_true]
  · have plain : IA64GenericBookkeeping.plainAndMask (~~~(mask &&& 0x3e)) := by
      unfold IA64GenericBookkeeping.plainAndMask
      bv_decide
    cases kind with
    | set =>
      simp only [cChanges, changes, UserMaskWriteEmission.cMask, if_neg empty, orIR, if_neg noAll,
        UserMaskWriteEmission.writePublication]
    | reset =>
      simp only [cChanges, changes, UserMaskWriteEmission.cMask, if_neg empty,
        IA64GenericBookkeeping.andIR_plain _ _ _ plain, UserMaskWriteEmission.writePublication]

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (kind : Kind) (i : IA64Tcg.Slot) : List GenericIR :=
  if reserved i.imm then
    [.stI64 (.literal 0x30) .isr] ++ moveIR .ip (.literal i.ip) ++
      cHelper host f site (.raiseException 27 i.ip i.raw (BitVec.ofNat 32 i.ri.val))
  else cChanges kind i.imm

def body (f : Options) (site : Nat) (kind : Kind) (i : IA64Tcg.Slot) : List GenericIR :=
  if reserved i.imm then
    [.stI64 (.literal 0x30) .isr, .movI64 .ip (.literal i.ip)] ++
      helper f site (.raiseException 27 i.ip i.raw (BitVec.ofNat 32 i.ri.val))
  else changes kind i.imm

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (kind : Kind) (i : IA64Tcg.Slot) : cBody host f site kind i = body f site kind i := by
  simp [cBody, body, NativeTransferEmission.helper_matches, changesPublication]
  rfl

def cEndsBeforeRetire (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  let fact := NativeRegisterEmission.cFact flags.zero flags.one i.qp
  reserved i.imm && fact != some false && (i.qp == 0 || fact == some true)

def endsBeforeRetire (flags : Flags) (i : IA64Tcg.Slot) : Bool :=
  match NativeRegisterEmission.specFact flags.zero flags.one i.qp with
  | some false => false
  | some true => reserved i.imm
  | none => reserved i.imm && i.qp == 0

theorem stopPublication (flags : Flags) (i : IA64Tcg.Slot) :
    cEndsBeforeRetire flags i = endsBeforeRetire flags i := by
  rw [cEndsBeforeRetire, NativeRegisterEmission.cachedQualifier_matches]
  cases known : NativeRegisterEmission.specFact flags.zero flags.one i.qp with
  | none =>
    have active : ((none : Option Bool) != some false) = true := rfl
    simp [endsBeforeRetire, known, active]
  | some value => cases value <;> simp [endsBeforeRetire, known]

def faultPrefix (i : IA64Tcg.Slot) (flags : Flags) : List Op :=
  let c := flags.context
  let slot := IA64Add.realSlot i.ri
  [.control (emitRI c.knownRI slot.number), .control (emitDebug c.debugDynamic c.debugFlag ⟨i.ip, slot.number⟩)] ++
  (if c.trackSuppression then [.storeSuppressionMaskFromPsr] else []) ++
  [.call (.writePr i.imm 0)]

def cLower (host : IA64HelperEmitters.Host) (f : Options) (kind : Kind) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (cBody host f (12 * site) kind i)
  | _ => NativeRegisterEmission.cLower host f.toGenericOptions (12 * site) op

def lower (f : Options) (kind : Kind) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) : Option (List GenericIR) :=
  match op with
  | .call (.writePr ..) => some (body f (12 * site) kind i)
  | _ => NativeRegisterEmission.lower f.toGenericOptions (12 * site) op

theorem lowerPublication (host : IA64HelperEmitters.Host) (f : Options) (kind : Kind)
    (i : IA64Tcg.Slot) (site : Nat) (op : LinearOp) :
    cLower host f kind i site op = lower f kind i site op := by
  cases op <;> simp [cLower, lower, NativeRegisterEmission.lower_matches]
  rename_i call
  cases call <;> simp [cLower, lower, bodyPublication, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (kind : Kind)
    (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f kind i) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (if cEndsBeforeRetire flags i then faultPrefix i flags else NativeRegisterEmission.cI24Slot i flags stop))

def slot (f : Options) (flags : Flags) (kind : Kind) (i : IA64Tcg.Slot) (stop : Bool) :
    Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f kind i) 0
    (NativeRegisterEmission.linear 0x28e000000000 (if endsBeforeRetire flags i then faultPrefix i flags else NativeRegisterEmission.i24SlotIR i flags stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (kind : Kind)
    (i : IA64Tcg.Slot) (stop : Bool) : cSlot host f flags kind i stop = slot f flags kind i stop := by
  have lowered := funext (fun site => funext (lowerPublication host f kind i site))
  simp [cSlot, slot, NativeRegisterEmission.i24Slot_matches, stopPublication, lowered]
  rfl

private theorem lowerSupported (f : Options) (kind : Kind) (i : IA64Tcg.Slot)
    (site : Nat) (op : LinearOp) (ok : NativeRegisterEmission.Supported op) :
    (lower f kind i site op).isSome = true := by
  cases op <;> try exact ok f.toGenericOptions (12 * site)
  rename_i call
  cases call <;> rfl

private theorem publishTotal (f : Options) (kind : Kind) (i : IA64Tcg.Slot)
    (site : Nat) (ops : List LinearOp) (safe : ∀ op ∈ ops, NativeRegisterEmission.Supported op) :
    (NativeRegisterEmission.publish (lower f kind i) site ops).isSome = true := by
  induction ops generalizing site with
  | nil => rfl
  | cons hd tl ih =>
    have first := lowerSupported f kind i site hd (safe hd List.mem_cons_self)
    have tail := ih (site + 1) (fun op mem => safe op (List.mem_cons_of_mem _ mem))
    cases h : lower f kind i site hd <;>
      cases t : NativeRegisterEmission.publish (lower f kind i) (site + 1) tl <;>
      simp_all [NativeRegisterEmission.publish]

theorem slotTotal (f : Options) (flags : Flags) (kind : Kind) (i : IA64Tcg.Slot) (stop : Bool) :
    (slot f flags kind i stop).isSome = true := by
  apply publishTotal
  intro raw mem
  obtain ⟨⟨op, atOp⟩, item, selected⟩ := List.mem_flatMap.mp mem
  have fromInternal := List.fst_mem_of_mem_zipIdx item
  by_cases ends : endsBeforeRetire flags i
  · have supported : NativeRegisterEmission.SupportedOps (faultPrefix i flags) := by
      intro before occurs atCode rawOp lowered
      simp only [faultPrefix, List.mem_append, List.mem_cons, List.not_mem_nil, or_false,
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

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags) (kind : Kind)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := decode kind low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags kind (projected wire) (cStop (templateBits low) index)
  else none

def Contract (kind : Kind) : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags kind low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags kind (rawOperands (slotBits low high index) ip index)
      (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (encoding kind low high index → actual.isSome = true)

theorem bundlePublication (kind : Kind) : Contract kind := by
  intro host f flags low high ip index
  obtain ⟨equalWire, present⟩ := decodeContract kind low high ip index
  rw [← equalWire]
  by_cases admitted : encoding kind low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : projected (decode kind low high ip index) =
        rawOperands (slotBits low high index) ip index := by
      rw [equalWire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands, slotPublication, slotTotal, and_self, implies_true]
  · have dead : (decode kind low high ip index).getLsbD 394 = false := by
      cases live : (decode kind low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

theorem sumPublication : Contract .set := bundlePublication .set
theorem rumPublication : Contract .reset := bundlePublication .reset

structure TranslationState where
  exitAfterBundle : Bool
  bigEndian : Bool
  fpWritten : BitVec 8
  deriving DecidableEq

def cTranslationState (kind : Kind) (flags : Flags) (i : IA64Tcg.Slot)
    (previous : TranslationState) : TranslationState :=
  let fact := NativeRegisterEmission.cFact flags.zero flags.one i.qp
  if fact == some false || reserved i.imm then previous
  else
    let writes := if (i.imm &&& (1#64 <<< 4#64)) != 0 then previous.fpWritten &&& ~~~1#8
      else previous.fpWritten
    let writes := if (i.imm &&& (1#64 <<< 5#64)) != 0 then writes &&& ~~~2#8 else writes
    let s := {previous with fpWritten := writes}
    if ((i.imm &&& UserMaskWriteEmission.cMask) &&& (1#64 <<< 1#64)) != 0 then
      let target := kind == .set
      let exit := if target != s.bigEndian then
        SystemRegisterWriteEmission.cPkrExitRequest s.exitAfterBundle flags i.qp
        else s.exitAfterBundle
      {s with exitAfterBundle := exit, bigEndian := if fact.isSome then target else s.bigEndian}
    else s

def translationState (kind : Kind) (flags : Flags) (i : IA64Tcg.Slot)
    (previous : TranslationState) : TranslationState :=
  let fact := NativeRegisterEmission.specFact flags.zero flags.one i.qp
  let execute := fact != some false && !reserved i.imm
  let changeEndian := execute && i.imm.getLsbD 1
  let target := kind == .set
  ⟨previous.exitAfterBundle || (changeEndian && (target != previous.bigEndian)),
   if changeEndian && fact == some true then target else previous.bigEndian,
   previous.fpWritten &&& (if execute && i.imm.getLsbD 4 then ~~~1#8 else -1) &&&
     (if execute && i.imm.getLsbD 5 then ~~~2#8 else -1)⟩

theorem translationStatePublication (kind : Kind) (flags : Flags) (i : IA64Tcg.Slot)
    (previous : TranslationState) :
    cTranslationState kind flags i previous = translationState kind flags i previous := by
  have bit1 (mask : Word) :
      (((mask &&& UserMaskWriteEmission.cMask) &&& (1#64 <<< 1#64)) != 0) = mask.getLsbD 1 := by
    unfold UserMaskWriteEmission.cMask
    bv_decide
  have bit4 (mask : Word) : ((mask &&& (1#64 <<< 4#64)) != 0) = mask.getLsbD 4 := by bv_decide
  have bit5 (mask : Word) : ((mask &&& (1#64 <<< 5#64)) != 0) = mask.getLsbD 5 := by bv_decide
  rcases previous with ⟨oldExit, oldBe, oldFp⟩
  have identityMask (value : BitVec 8) : (value &&& 255#8) = value := by bv_decide
  have targetSet : (Kind.set == Kind.set) = true := rfl
  have targetReset : (Kind.reset == Kind.set) = false := rfl
  cases qual : NativeRegisterEmission.specFact flags.zero flags.one i.qp with
  | none =>
    simp only [cTranslationState, translationState, NativeRegisterEmission.cachedQualifier_matches,
      SystemRegisterWriteEmission.pkrExitRequestPublication, SystemRegisterWriteEmission.pkrExitRequest,
      bit1, bit4, bit5, qual]
    cases k : kind <;> cases res : reserved i.imm <;> cases be : i.imm.getLsbD 1 <;>
      cases fl : i.imm.getLsbD 4 <;> cases fh : i.imm.getLsbD 5 <;> cases oldBe <;>
      simp_all [bne, identityMask]
  | some b =>
    simp only [cTranslationState, translationState, NativeRegisterEmission.cachedQualifier_matches,
      SystemRegisterWriteEmission.pkrExitRequestPublication, SystemRegisterWriteEmission.pkrExitRequest,
      bit1, bit4, bit5, qual]
    cases b <;> cases k : kind <;> cases res : reserved i.imm <;> cases be : i.imm.getLsbD 1 <;>
      cases fl : i.imm.getLsbD 4 <;> cases fh : i.imm.getLsbD 5 <;> cases oldBe <;>
      simp_all [bne, identityMask]

def FullContract (kind : Kind) : Prop :=
  Contract kind ∧ (∀ flags i previous, cTranslationState kind flags i previous =
    translationState kind flags i previous)

theorem sumCompletePublication : FullContract .set :=
  ⟨sumPublication, translationStatePublication .set⟩
theorem rumCompletePublication : FullContract .reset :=
  ⟨rumPublication, translationStatePublication .reset⟩

end UserMaskImmediateEmission
