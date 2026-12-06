/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace UserMaskWriteEmission

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Label Flags GenericIR LinearOp)
open NativeTransferEmission (Options cHelper helper grSource knownNat cKnownNat)
open IA64GenericBookkeeping (TcgValue moveIR andIR)

set_option maxHeartbeats 3000000
set_option maxRecDepth 16384

def format : Form := .mSystem 1 41 (.toStatus false)

def decode := bundleMOV_GRUM

def encoding (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format low high index

theorem decodeContract :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit format decode :=
  MOV_GRUM_complete

def rawOperands (raw : Slot) (ip : Word) (index : BitVec 2) : IA64Tcg.Slot :=
  {SystemRegisterReadEmission.rawOperands raw ip index with
    dst := (raw.extractLsb' 13 7).toFin, r3 := 0}

theorem recordPublication (u : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 2) :
    IA64Add.projectedADD (aRecord format u raw ip (index.zeroExtend 8)) =
      rawOperands raw ip index := by
  dsimp only [format, aRecord, aR1, aR2, aR3, aQualifier, rawOperands,
    SystemRegisterReadEmission.rawOperands, IA64Add.projectedADD, IA64Add.wireRI]
  generalize aRecordTail (.mSystem 1 41 (.toStatus false)) raw = tail
  have fields :
      let w := 1#1 ++ u.zeroExtend 32 ++ raw.zeroExtend 64 ++ ip ++ index.zeroExtend 8 ++
        reg raw 0 6 ++ reg raw 13 7 ++ (0 : BitVec 8) ++ (0 : BitVec 8) ++ tail
      w.extractLsb' 210 7 = raw.extractLsb' 13 7 ∧ w.extractLsb' 202 7 = 0 ∧
      w.extractLsb' 194 7 = 0 ∧ w.extractLsb' 218 6 = raw.extractLsb' 0 6 ∧
      w.extractLsb' 234 64 = ip ∧ w.extractLsb' 226 2 = index ∧
      w.extractLsb' 298 64 = raw.zeroExtend 64 := by
    dsimp only [reg]
    bv_decide
  rcases fields with ⟨value, zero, r3, qp, loc, ri, bits⟩
  rw [value, zero, r3, qp, loc, ri, bits]
  rfl

def cMask : Word := 0x3e
def cSp : Word := 1 <<< 20
def cUp : Word := 1 <<< 2

def cWriteUM (src : TcgValue Label) : List GenericIR :=
  let next : TcgValue Label := .guard .userMaskNext
  let masked : TcgValue Label := .guard .userMaskInput
  let secure : TcgValue Label := .guard .userMaskDone
  let oldUp : TcgValue Label := .guard .userMaskOldUP
  andIR next .psr (~~~cMask) ++ andIR masked src cMask ++ [.orI64 next next masked] ++
    andIR secure .psr cSp ++ [.brcondI64 false secure 0 .userMaskDone] ++
    andIR next next (~~~ cUp) ++ andIR oldUp .psr cUp ++
    [.orI64 next next oldUp, .setLabel .userMaskDone] ++ moveIR .psr next

def writeUM (src : TcgValue Label) : List GenericIR :=
  let next : TcgValue Label := .guard .userMaskNext
  let masked : TcgValue Label := .guard .userMaskInput
  let secure : TcgValue Label := .guard .userMaskDone
  let oldUp : TcgValue Label := .guard .userMaskOldUP
  [.andI64 next .psr (.literal 0xffffffffffffffc1), .andI64 masked src (.literal 0x3e),
   .orI64 next next masked, .andI64 secure .psr (.literal 0x100000),
   .brcondI64 false secure 0 .userMaskDone, .andI64 next next (.literal 0xfffffffffffffffb),
   .andI64 oldUp .psr (.literal 4), .orI64 next next oldUp, .setLabel .userMaskDone,
   .movI64 .psr next]

theorem writePublication (src : TcgValue Label) : cWriteUM src = writeUM src := by
  rfl

def cBody (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (i : IA64Tcg.Slot) : List GenericIR :=
  let src := grSource i.dst
  let forbidden : TcgValue Label := .guard .systemReservedGood
  let issue := cHelper host f
  SystemRegisterWriteEmission.valueNaT issue site i (cKnownNat f i.dst) ++
    andIR forbidden src (~~~cMask) ++
    [.brcondI64 false forbidden 0 .systemReservedGood, .stI64 (.literal 0x30) .isr] ++
    moveIR .ip (.literal i.ip) ++
    issue (site + 1) (.raiseException 27 i.ip i.raw (BitVec.ofNat 32 i.ri.val)) ++
    [.setLabel .systemReservedGood] ++ cWriteUM src

def body (f : Options) (site : Nat) (i : IA64Tcg.Slot) : List GenericIR :=
  let src := grSource i.dst
  let forbidden : TcgValue Label := .guard .systemReservedGood
  let issue := helper f
  SystemRegisterWriteEmission.valueNaT issue site i (knownNat f i.dst) ++
    [.andI64 forbidden src (.literal 0xffffffffffffffc1),
     .brcondI64 false forbidden 0 .systemReservedGood, .stI64 (.literal 0x30) .isr,
     .movI64 .ip (.literal i.ip)] ++
    issue (site + 1) (.raiseException 27 i.ip i.raw (BitVec.ofNat 32 i.ri.val)) ++
    [.setLabel .systemReservedGood] ++ writeUM src

theorem bodyPublication (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
    (i : IA64Tcg.Slot) : cBody host f site i = body f site i := by
  have issue := funext (fun n => funext (NativeTransferEmission.helper_matches host f n))
  rw [cBody, issue, NativeTransferEmission.knownNat_matches, writePublication]
  simp [body, andIR, cMask, moveIR, List.append_assoc]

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
  cases call <;> simp [cLower, lower, bodyPublication, NativeRegisterEmission.lower_matches]

def cSlot (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (i : IA64Tcg.Slot) (stop : Bool) : Option (List GenericIR) :=
  NativeRegisterEmission.publish (cLower host f i) 0
    (NativeRegisterEmission.linear NativeRegisterEmission.cI24SuppressionMask
      (NativeRegisterEmission.cI24Slot i flags stop))

def slot (f : Options) (flags : Flags) (i : IA64Tcg.Slot) (stop : Bool) :
    Option (List GenericIR) :=
  NativeRegisterEmission.publish (lower f i) 0
    (NativeRegisterEmission.linear 0x28e000000000 (NativeRegisterEmission.i24SlotIR i flags stop))

theorem slotPublication (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (i : IA64Tcg.Slot) (stop : Bool) : cSlot host f flags i stop = slot f flags i stop := by
  have lowered := funext (fun site => funext (lowerPublication host f i site))
  simp [cSlot, slot, NativeRegisterEmission.i24Slot_matches, lowered]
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
  exact NativeRegisterEmission.supportedSlot _ _ _ op (List.fst_mem_of_mem_zipIdx item) atOp raw selected

def cBundle (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2) : Option (List GenericIR) :=
  let wire := decode low high ip index
  if wire.getLsbD 394 then
    cSlot host f flags (IA64Add.projectedADD wire) (cStop (templateBits low) index)
  else none

def Contract : Prop :=
  ∀ (host : IA64HelperEmitters.Host) (f : Options) (flags : Flags)
    (low high ip : Word) (index : BitVec 2),
  let actual := cBundle host f flags low high ip index
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format) low high ip index
  let expected := if wire.getLsbD 394 then
    slot f flags (rawOperands (slotBits low high index) ip index)
      (IA64Add.templateAddStop (templateBits low) index)
    else none
  actual = expected ∧ (encoding low high index → actual.isSome = true)

theorem bundlePublication : Contract := by
  intro host f flags low high ip index
  obtain ⟨equalWire, present⟩ := decodeContract low high ip index
  rw [← equalWire]
  by_cases admitted : encoding low high index
  · have live := present.mpr admitted
    have stop := IA64Add.emittedStop_matches (templateBits low) index admitted.1
    have operands : IA64Add.projectedADD (decode low high ip index) =
        rawOperands (slotBits low high index) ip index := by
      rw [equalWire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits),
        recordPublication]
    simp only [cBundle, live, if_true, stop, operands, slotPublication, slotTotal, and_self, implies_true]
  · have dead : (decode low high ip index).getLsbD 394 = false := by
      cases live : (decode low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (present.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

theorem publication : Contract ∧
    (∀ previous flags qp, SystemRegisterWriteEmission.cPkrExitRequest previous flags qp =
      SystemRegisterWriteEmission.pkrExitRequest previous flags qp) :=
  ⟨bundlePublication, SystemRegisterWriteEmission.pkrExitRequestPublication⟩

end UserMaskWriteEmission
