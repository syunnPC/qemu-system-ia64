/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64SystemM24

open FullDecodeSpec FullDecodeImplementation IA64Add IA64FenceEmission

inductive Form where
  | syncI | fwb | srlzI | srlzD

def encodingForm : Form → FullDecodeSpec.Form
  | .syncI => .mSystem 0 51 .noOperands
  | .fwb => .mSystem 0 32 .noOperands
  | .srlzI => .mSystem 0 49 .noOperands
  | .srlzD => .mSystem 0 48 .noOperands

def wire : Form → Word → Word → Word → BitVec 2 → Observation
  | .syncI => bundleSYNC_I
  | .fwb => bundleFWB
  | .srlzI => bundleSRLZ
  | .srlzD => bundleSRLZ_D

theorem wire_matches (f : Form) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm f) (wire f) := by
  cases f
  · exact SYNC_I_complete
  · exact FWB_complete
  · exact SRLZ_complete
  · exact SRLZ_D_complete

def legal (f : Form) (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (encodingForm f) low high index

theorem selected (f : Form) (low high ip : Word) (index : BitVec 2)
    (encoding : legal f low high index) :
    (wire f low high ip index).getLsbD 394 = true ∧
    projectedSlot (wire f low high ip index) = referenceDecoded (slotBits low high index) ip index := by
  have bound := wire_matches f low high ip index
  refine ⟨bound.2.mpr encoding, ?_⟩
  rw [bound.1]
  obtain ⟨valid, inRange, unit, bits⟩ := encoding
  simp only [aBundle, if_pos (And.intro valid inRange), aOpcode, if_pos (And.intro unit bits)]
  apply record_matches
  cases f <;> rfl

-- SDM vol. 3 pp. 3:141 and 3:259 distinguish an optional write-buffer hint
-- and instruction-cache synchronization. This lemma describes QEMU's empty
-- generator arms. Neither arm publishes an ordering-mask operation.
def cEmptyBody (qp : BitVec 6) (known : Option Bool) : List Op :=
  if known = some false then []
  else if qp = 0 ∨ known = some true then []
  else [.brcondEqI64 qp 0, .setLabel]

def emptyBody (qp : BitVec 6) (known : Option Bool) : List Op :=
  match known with
  | some _ => []
  | none => if qp = 0 then [] else [.brcondEqI64 qp 0, .setLabel]

theorem emptyBody_matches (qp : BitVec 6) (known : Option Bool) :
    cEmptyBody qp known = emptyBody qp known := by
  cases known with
  | none => by_cases p : qp = 0#6 <;> simp [p, cEmptyBody, emptyBody]
  | some v => cases v <;> simp [cEmptyBody, emptyBody]

def outcome (s : Joined α) (qp : BitVec 6) : IA64Tcg.Outcome α :=
  if IA64Tcg.SDM.qualified s.data qp.toFin then .committed s.data else .nullified s.data

theorem publicationFor (host : Host) (abi : Abi) (site : Nat) (s : IA64Slot.State)
    (ip : Word) (slot : IA64Slot.Slot) (c : Context) (body : List Op)
    (options : IA64GenericTail.ExitOptions) :
    sourceSlotPublication host abi site s ⟨ip, slot.number⟩ slot c body options =
    referenceSlotPublication abi site s ip slot c body options := by
  have same := congrArg (fun x : SlotPublication => {x with body := body})
    (slotPublication host abi site s ip slot c 0 none options)
  exact same

theorem emptyStream {α : Type} (f : Form) (low high ip : Word) (index : BitVec 2)
    (s : Joined α) (context : Context) (cachedRI : Option (BitVec 8))
    (knownZero knownOne : Word) (host : Host) (abi : Abi) (site : Nat)
    (tb : TbContext) (pcNext : Word)
    (empty : f = .syncI ∨ f = .fwb) (encoding : legal f low high index) :
    let raw := slotBits low high index
    let reference := referenceDecoded raw ip index
    let qp := raw.extractLsb' 0 6
    let c := {context with knownRI := cachedRI.map (fun v : BitVec 8 => v.zeroExtend 64)}
    let template := templateBits low
    let srcC := {c with stopAfter := cStop template index}
    let refC := {c with stopAfter := templateAddStop template index}
    PredicateSound knownZero knownOne qp (runtimePredicate s) →
    EntryFacts s reference refC →
    let w := wire f low high ip index
    let src := projectedSlot w
    let sqp := w.extractLsb' 218 6
    let actual := sourceSlotPublication host abi site s.control ⟨src.ip, (realSlot src.ri).number⟩
      (realSlot src.ri) srcC (cEmptyBody sqp (cachedPredicate knownZero knownOne sqp)) tb.options
    let expected := referenceSlotPublication abi site s.control reference.ip (realSlot reference.ri) refC
      (emptyBody qp (cachedPredicate knownZero knownOne qp)) tb.options
    w.getLsbD 394 = true ∧
    Stream.sourceSlot actual src.ip (realSlot src.ri) srcC
      (sourceTerminal host abi (site + 4) c.trackSuppression tb) pcNext =
    Stream.referenceStream expected reference.ip (realSlot reference.ri) refC
      (referenceTerminal abi (site + 4) c.trackSuppression tb) pcNext ∧
    emittedSlot s src (outcome s sqp) srcC =
      referenceSlot s reference (outcome s qp) refC := by
  dsimp
  intro _sound entry
  obtain ⟨allocated, decoded⟩ := selected f low high ip index encoding
  have qualifier := congrArg IA64Tcg.Slot.qp decoded
  have qp : (wire f low high ip index).extractLsb' 218 6 =
      (slotBits low high index).extractLsb' 0 6 := congrArg BitVec.ofFin qualifier
  have stop := emittedStop_matches (templateBits low) index encoding.1
  let c := {context with knownRI := cachedRI.map (fun v : BitVec 8 => v.zeroExtend 64)}
  have width : ∀ ri, c.knownRI = some ri → ri < 256#64 := by
    cases cachedRI with
    | none => simp [c]
    | some v =>
      intro ri h
      rw [← Option.some.inj h]
      bv_decide
  rw [decoded, qp, stop, terminalPublication]
  refine ⟨allocated, ?_, emittedSlot_eq _ _ _ _ entry⟩
  simp only [referenceDecoded, emptyBody_matches, publicationFor]
  exact Stream.streamMatches _ _ _ _ _ _ width

abbrev syncIStream {α : Type} low high ip index s c ri zero one host abi site tb next :=
  @emptyStream α .syncI low high ip index s c ri zero one host abi site tb next (Or.inl rfl)
abbrev fwbStream {α : Type} low high ip index s c ri zero one host abi site tb next :=
  @emptyStream α .fwb low high ip index s c ri zero one host abi site tb next (Or.inr rfl)

namespace Serialize

open IA64Slot
open IA64GenericBookkeeping (GenericIR)

inductive Kind where
  | instruction | data

def form : Kind → Form
  | .instruction => .srlzI
  | .data => .srlzD

-- SDM vol. 3 p. 3:249 distinguishes instruction_serialize (including fetch)
-- from data_serialize (processor resources affecting execution or data access).
-- QEMU encodes the selection as the second helper operand.
def instructionOperand : Kind → BitVec 32
  | .instruction => 1
  | .data => 0

structure ExtractAvailability where
  atRI : Bool
  low43 : Bool
  low2 : Bool
  immediateAnd : Bool

def tmp : IA64GenericBookkeeping.TcgValue Stream.Label := .guard .faultRI64

def sourceExtract (caps : ExtractAvailability) : List Stream.IR :=
  if caps.atRI then [.extractI64 tmp .psr 41 2]
  else if caps.low43 then [.extractI64 tmp .psr 0 43, .shrI64 tmp tmp 41]
  else if caps.immediateAnd then
    [.shrI64 tmp .psr 41] ++
      if caps.low2 then [.extractI64 tmp tmp 0 2] else [.andI64 tmp tmp (.literal 3)]
  else [.shlI64 tmp .psr (64 - 2 - 41), .shrI64 tmp tmp (64 - 2)]

def referenceExtract (caps : ExtractAvailability) : List Stream.IR :=
  if caps.atRI then [.extractI64 tmp .psr 41 2]
  else match caps.low43, caps.immediateAnd, caps.low2 with
    | true, _, _ => [.extractI64 tmp .psr 0 43, .shrI64 tmp tmp 41]
    | false, true, true => [.shrI64 tmp .psr 41, .extractI64 tmp tmp 0 2]
    | false, true, false => [.shrI64 tmp .psr 41, .andI64 tmp tmp (.literal 3)]
    | false, false, _ => [.shlI64 tmp .psr 21, .shrI64 tmp tmp 62]

theorem extractMatches (caps : ExtractAvailability) : sourceExtract caps = referenceExtract caps := by
  rcases caps with ⟨a, b, c, d⟩
  cases a <;> cases b <;> cases c <;> cases d <;> rfl

theorem extractAlternatives (psr : IA64Slot.Word) :
    let field := psr.extractLsb' 41 2 |>.zeroExtend 64
    (((psr &&& 0x7ffffffffff#64) >>> 41#64) = field) ∧
    (((psr >>> 41#64) &&& 3#64) = field) ∧
    (((psr <<< 21#64) >>> 62#64) = field) := by bv_decide

def sourceExit (caps : ExtractAvailability) (bundle : IA64Slot.Word) (slot : IA64Slot.Slot)
    (group : Bool) : List Stream.IR :=
  [.st8I32 (if group then 1 else 0) .groupStart] ++
    if slot.number + 1 ≥ 3#64 then
      sourceExtract caps ++
        [.extrlI64I32 .faultRI32 tmp, .stTempI32 .faultRI32 .faultSlot] ++
        Stream.clearRI ++ [.movI64 .ip (.literal (bundle + 16)), .generic (.exitTb 0)]
    else [.stI32 ((slot.number + 1).truncate 32) .faultSlot] ++
      Stream.sourceWrites (emitRI none (slot.number + 1)) ++
      [.movI64 .ip (.literal bundle), .generic (.exitTb 0)]

def referenceExit (caps : ExtractAvailability) (bundle : IA64Slot.Word) (slot : IA64Slot.Slot)
    (group : Bool) : List Stream.IR :=
  let next := IA64Slot.SDM.successor bundle slot false
  [.st8I32 (if group then 1 else 0) .groupStart] ++
    (if slot = .third then
      referenceExtract caps ++
        [.extrlI64I32 .faultRI32 tmp, .stTempI32 .faultRI32 .faultSlot] ++ Stream.clearRI
     else [.stI32 (next.slot.truncate 32) .faultSlot] ++ Stream.referenceRI none next.slot) ++
    [.movI64 .ip (.literal next.bundle), .generic (.exitTb 0)]

theorem exitMatches (caps : ExtractAvailability) (bundle : IA64Slot.Word) (slot : IA64Slot.Slot)
    (group : Bool) : sourceExit caps bundle slot group = referenceExit caps bundle slot group := by
  cases slot <;> simp [sourceExit, referenceExit, extractMatches, IA64Slot.Slot.number, IA64Slot.SDM.successor] <;> rfl

def sourceSerialize (host : Host) (abi : Abi) (site : Nat) (kind : Kind) (caps : ExtractAvailability)
    (completed : SlotPublication) (bundle : IA64Slot.Word) (slot : IA64Slot.Slot) (c : Context) :
    List Stream.IR :=
  (IA64GenericTail.cEmitHelper host abi site (.tlbSerialize 1 (instructionOperand kind))).map
    GenericIR.generic ++
    Stream.sourceWritesAt .serializedHistory (emitSuccess c.knownIC c.record c.trackSuppression bundle) ++
    Stream.beforeCallsAt .serializedSuppression Stream.cGuardAnd completed.afterBody ++
    sourceExit caps bundle slot c.stopAfter

def referenceSerialize (abi : Abi) (site : Nat) (kind : Kind) (caps : ExtractAvailability)
    (completed : SlotPublication) (bundle : IA64Slot.Word) (slot : IA64Slot.Slot) (c : Context) :
    List Stream.IR :=
  (IA64GenericTail.emitHelper abi site (.tlbSerialize 1 (instructionOperand kind))).map GenericIR.generic ++
    Stream.referenceHistoryAt .serializedHistory c.knownIC c.record bundle ++
    Stream.beforeCallsAt .serializedSuppression Stream.guardAnd completed.afterBody ++
    referenceExit caps bundle slot c.stopAfter

theorem serializeMatches (host : Host) (abi : Abi) (site : Nat) (kind : Kind)
    (caps : ExtractAvailability) (completed : SlotPublication) (bundle : IA64Slot.Word)
    (slot : IA64Slot.Slot) (c : Context) :
    sourceSerialize host abi site kind caps completed bundle slot c =
      referenceSerialize abi site kind caps completed bundle slot c := by
  simp only [sourceSerialize, referenceSerialize, IA64GenericTail.helperPublication,
    Stream.historyAtMatches, Stream.beforeCallsAtMatches, exitMatches]

def sourceChoose (qp : BitVec 6) (known : Option Bool) (taken untaken : List Stream.IR) : List Stream.IR :=
  if known = some false then untaken
  else if qp = 0 ∨ known = some true then taken
  else [.brcondI64 false (.pr qp.toFin) 0 .predicate] ++ taken ++ [.setLabel .predicate] ++ untaken

def referenceChoose (qp : BitVec 6) (known : Option Bool) (taken untaken : List Stream.IR) : List Stream.IR :=
  match known with
  | some false => untaken
  | some true => taken
  | none => if qp = 0 then taken else
      [.brcondI64 false (.pr qp.toFin) 0 .predicate] ++ taken ++ [.setLabel .predicate] ++ untaken

theorem chooseMatches (qp : BitVec 6) (known : Option Bool) (taken untaken : List Stream.IR) :
    sourceChoose qp known taken untaken = referenceChoose qp known taken untaken := by
  cases known with
  | none => by_cases z : qp = 0#6 <;> simp [sourceChoose, referenceChoose, z]
  | some a => cases a <;> simp [sourceChoose, referenceChoose]

def executesSerialization (qp : BitVec 6) (known : Option Bool)
    (runtime : BitVec 6 → FullDecodeSpec.Word) : Bool :=
  if known = some false then false
  else if qp = 0 ∨ known = some true then true
  else runtime qp != 0

theorem predicateSelectsSerialization (qp : BitVec 6) (zero one : FullDecodeSpec.Word)
    (runtime : BitVec 6 → FullDecodeSpec.Word) (sound : PredicateSound zero one qp runtime) :
    executesSerialization qp (cachedPredicate zero one qp) runtime = qualifierTrue qp runtime := by
  cases known : cachedPredicate zero one qp with
  | none => by_cases z : qp = 0#6 <;> simp [executesSerialization, qualifierTrue, z]
  | some b => cases b <;> simp [executesSerialization, sound _ known]


theorem completeStream {α : Type} (kind : Kind) (low high ip : FullDecodeSpec.Word)
    (index : BitVec 2) (s : Joined α) (context : Context) (cachedRI : Option (BitVec 8))
    (knownZero knownOne : FullDecodeSpec.Word) (host : Host) (abi : Abi) (site : Nat)
    (tb : TbContext) (pcNext : FullDecodeSpec.Word) (caps : ExtractAvailability)
    (encoding : legal (form kind) low high index) :
    let raw := slotBits low high index
    let ref := referenceDecoded raw ip index
    let qp := raw.extractLsb' 0 6
    let c := {context with knownRI := cachedRI.map (fun v : BitVec 8 => v.zeroExtend 64)}
    let template := templateBits low
    let srcC := {c with stopAfter := cStop template index}
    let refC := {c with stopAfter := templateAddStop template index}
    let w := wire (form kind) low high ip index
    let src := projectedSlot w
    let sqp := w.extractLsb' 218 6
    let srcSlot := realSlot src.ri
    let refSlot := realSlot ref.ri
    let srcOrd := sourceSlotPublication host abi site s.control ⟨src.ip, srcSlot.number⟩
      srcSlot srcC [] tb.options
    let refOrd := referenceSlotPublication abi site s.control ref.ip refSlot refC [] tb.options
    let srcDone := sourceSlotPublication host abi (site + 5) s.control ⟨src.ip, srcSlot.number⟩
      srcSlot srcC [] tb.options
    let refDone := referenceSlotPublication abi (site + 5) s.control ref.ip refSlot refC [] tb.options
    let srcTaken := sourceSerialize host abi (site + 9) kind caps srcDone src.ip srcSlot srcC
    let refTaken := referenceSerialize abi (site + 9) kind caps refDone ref.ip refSlot refC
    let srcUntaken := Stream.sourcePost srcOrd src.ip srcSlot srcC
      (sourceTerminal host abi (site + 4) c.trackSuppression tb) pcNext
    let refUntaken := Stream.referencePost refOrd ref.ip refSlot refC
      (referenceTerminal abi (site + 4) c.trackSuppression tb) pcNext
    w.getLsbD 394 = true ∧
      Stream.sourcePrefix srcOrd srcSlot srcC ++
        sourceChoose sqp (cachedPredicate knownZero knownOne sqp) srcTaken srcUntaken =
      Stream.referencePrefix refOrd refSlot refC ++
        referenceChoose qp (cachedPredicate knownZero knownOne qp) refTaken refUntaken := by
  dsimp
  obtain ⟨allocated, decoded⟩ := selected (form kind) low high ip index encoding
  have qualifier := congrArg IA64Tcg.Slot.qp decoded
  have qp : (wire (form kind) low high ip index).extractLsb' 218 6 =
      (slotBits low high index).extractLsb' 0 6 := congrArg BitVec.ofFin qualifier
  have stop := emittedStop_matches (templateBits low) index encoding.1
  let c := {context with knownRI := cachedRI.map (fun v : BitVec 8 => v.zeroExtend 64)}
  have width : ∀ ri, c.knownRI = some ri → ri < 256#64 := by
    cases cachedRI with
    | none => simp [c]
    | some v =>
      intro ri h
      rw [← Option.some.inj h]
      bv_decide
  refine ⟨allocated, ?_⟩
  rw [decoded, qp, stop, terminalPublication]
  simp only [referenceDecoded, publicationFor, Stream.postMatches, serializeMatches, chooseMatches]
  exact congrArg (fun ops => ops ++ _) (Stream.prefixMatches _ _ _ width)

abbrev srlzIStream {α : Type} := @completeStream α .instruction
abbrev srlzDStream {α : Type} := @completeStream α .data

end Serialize

end IA64SystemM24
