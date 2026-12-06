/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FenceEmission

open IA64Add IA64Slot

abbrev Host := IA64HelperEmitters.Host
abbrev Abi := IA64GenericTail.Abi
abbrev Helper := IA64GenericTail.Helper
abbrev TailOp := IA64GenericTail.Operation

-- Translation-time publication. In particular a dynamically guarded call is
-- present in the IR even when its guard is false for a particular CPU state.
inductive CallGuard where
  | always | debugEnabled | savedSuppression
  deriving DecidableEq

structure Publication where
  guard : CallGuard
  ops : List TailOp
  deriving DecidableEq

def sourceSites : Effect → List (CallGuard × Helper)
  | .debug addr => [(.always, .debug addr.bundle (addr.slot.truncate 32))]
  | .clearSuppression => [(.always, .clearSuppression)]
  | .native request => [(.always, .native request.target.bundle request.source.bundle
      (request.packedSlots.truncate 32) (request.conditions.truncate 32) request.syndrome)]
  | .ifNonzero (.input .savedSuppression) body =>
      (sourceSites body).map (fun (_, helper) => (.savedSuppression, helper))
  | .ifNonzero _ body =>
      (sourceSites body).map (fun (_, helper) => (.debugEnabled, helper))
  | .sequence first next => sourceSites first ++ sourceSites next
  | _ => []

structure SlotPublication where
  beforeBody : List Publication
  body : List Op
  afterBody : List Publication
  slotExit : List TailOp
  deriving DecidableEq

def sourceSlotPublication (host : Host) (abi : Abi) (site : Nat)
    (s : State) (address : Address) (slot : Slot) (c : Context) (body : List Op)
    (exit : IA64GenericTail.ExitOptions) : SlotPublication :=
  let publish := fun idx request =>
    Publication.mk request.1 (IA64GenericTail.cEmitHelper host abi idx request.2)
  let debug := emitDebug c.debugDynamic c.debugFlag address
  let success := emitSuccess c.knownIC c.record c.trackSuppression address.bundle
  let native := emitNative s false c.trapDynamic c.singleStepFlag
    c.virtualAddress c.vaImplemented c.paImplemented address.bundle slot false
  ⟨(sourceSites debug).map (publish site), body,
   (sourceSites success).map (publish (site + 1)) ++ (sourceSites native).map (publish (site + 2)),
   if c.trackSuppression then IA64GenericTail.cExit host abi (site + 3) exit else []⟩

def referenceSlotPublication (abi : Abi) (site : Nat)
    (s : State) (bundle : IA64Slot.Word) (slot : Slot) (c : Context) (body : List Op)
    (exit : IA64GenericTail.ExitOptions) : SlotPublication :=
  let debug := IA64GenericTail.emitHelper abi site (.debug bundle (slot.number.truncate 32))
  let before := if c.debugDynamic then [⟨.debugEnabled, debug⟩]
                else if c.debugFlag then [⟨.always, debug⟩] else []
  let clear := if c.trackSuppression then
      [⟨.savedSuppression, IA64GenericTail.emitHelper abi (site + 1) .clearSuppression⟩] else []
  let trap := SDM.trapPayload s bundle slot false
  let native := if c.trapDynamic || c.singleStepFlag ||
      !(if c.virtualAddress then c.vaImplemented else c.paImplemented) then
      [⟨.always, IA64GenericTail.emitHelper abi (site + 2)
        (.native trap.target.bundle bundle (trap.packedSlots.truncate 32) 0 0)⟩] else []
  ⟨before, body, clear ++ native,
    if c.trackSuppression then IA64GenericTail.exit abi (site + 3) exit else []⟩

theorem slotPublication (host : Host) (abi : Abi) (site : Nat) (s : State)
    (bundle : IA64Slot.Word) (slot : Slot) (c : Context) (qp : BitVec 6)
    (known : Option Bool) (exit : IA64GenericTail.ExitOptions) :
    sourceSlotPublication host abi site s ⟨bundle, slot.number⟩ slot c (emittedBody qp known) exit =
      referenceSlotPublication abi site s bundle slot c (expectedBody qp known) exit := by
  have history : sourceSites (emitSuccess c.knownIC c.record c.trackSuppression bundle) =
      if c.trackSuppression then [(.savedSuppression, .clearSuppression)] else [] := by
    cases c.knownIC with
    | none => cases c.record <;> cases c.trackSuppression <;> rfl
    | some v => cases v <;> cases c.record <;> cases c.trackSuppression <;> rfl
  have debug : (sourceSites (emitDebug c.debugDynamic c.debugFlag ⟨bundle, slot.number⟩)) =
      if c.debugDynamic then [(.debugEnabled, .debug bundle (slot.number.truncate 32))]
      else if c.debugFlag then [(.always, .debug bundle (slot.number.truncate 32))] else [] := by
    cases c.debugDynamic <;> cases c.debugFlag <;> rfl
  have native : sourceSites (emitNative s false c.trapDynamic c.singleStepFlag
      c.virtualAddress c.vaImplemented c.paImplemented bundle slot false) =
      if c.trapDynamic || c.singleStepFlag ||
        !(if c.virtualAddress then c.vaImplemented else c.paImplemented) then
        [(.always, .native (SDM.trapPayload s bundle slot false).target.bundle bundle
          ((SDM.trapPayload s bundle slot false).packedSlots.truncate 32) 0 0)] else [] := by
    unfold emitNative
    generalize (c.trapDynamic || c.singleStepFlag ||
      !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = needed
    cases needed <;> cases slot <;> rfl
  dsimp only [sourceSlotPublication, referenceSlotPublication]
  rw [emittedBody_matches, history, debug, native]
  generalize (c.trapDynamic || c.singleStepFlag ||
    !(if c.virtualAddress then c.vaImplemented else c.paImplemented)) = needed
  cases c.debugDynamic <;> cases c.debugFlag <;> cases c.trackSuppression <;> cases needed <;>
    simp [IA64GenericTail.exitPublication, IA64GenericTail.helperPublication]

-- The bundle translator can carry on after MF or MF.A. This slice models the
-- surrounding terminal publication only when the generic translator ends the TB.
structure TbContext where
  endsTb : Bool
  chainSlot : Nat
  natSafe : Bool
  knownNatsClear : Bool
  incomingNatClear : Bool
  noGotoTb : Bool
  samePage : Bool
  tbRW : IA64Slot.Word
  splitWxDiff : IA64Slot.Word
  options : IA64GenericTail.ExitOptions

inductive Terminal where
  | continuation
  | linear (ops : List TailOp)
  | natKeyCheck (branchOnNonzero : Bool) (direct lookup : List TailOp)
  deriving DecidableEq

def sourceTerminal (host : Host) (abi : Abi) (site : Nat) (trackedSuppression : Bool)
    (t : TbContext) : Terminal :=
  if trackedSuppression || !t.endsTb then .continuation
  else
    let lookup := IA64GenericTail.cExit host abi site t.options
    if slotValid : t.chainSlot < 2 then
      if t.natSafe && !t.options.irqDeferred && (!t.noGotoTb && t.samePage) then
        let direct := IA64GenericTail.cDirect abi t.options t.tbRW t.splitWxDiff ⟨t.chainSlot, slotValid⟩
        if !t.knownNatsClear then .natKeyCheck t.incomingNatClear direct lookup
        else .linear direct
      else .linear lookup
    else .linear lookup

def referenceTerminal (abi : Abi) (site : Nat) (trackedSuppression : Bool) (t : TbContext) : Terminal :=
  if !t.endsTb || trackedSuppression then .continuation
  else
    let lookup := IA64GenericTail.exit abi site t.options
    if slotValid : t.chainSlot < 2 then
      if !t.noGotoTb && t.samePage && !t.options.irqDeferred && t.natSafe then
        let direct := IA64GenericTail.direct abi t.options t.tbRW t.splitWxDiff ⟨t.chainSlot, slotValid⟩
        if t.knownNatsClear then .linear direct
        else .natKeyCheck t.incomingNatClear direct lookup
      else .linear lookup
    else .linear lookup

theorem terminalPublication (host : Host) (abi : Abi) (site : Nat)
    (trackedSuppression : Bool) (t : TbContext) :
    sourceTerminal host abi site trackedSuppression t =
      referenceTerminal abi site trackedSuppression t := by
  simp only [sourceTerminal, referenceTerminal, IA64GenericTail.exitPublication,
    IA64GenericTail.directPublication]
  cases trackedSuppression <;> cases t.endsTb <;> cases t.noGotoTb <;> cases t.samePage <;>
    cases t.options.irqDeferred <;> cases t.natSafe <;> cases t.knownNatsClear <;> rfl

theorem bundleFencePublication {α : Type} (form : Form)
    (low high ip : IA64Slot.Word) (index : BitVec 2) (s : Joined α) (c : Context)
    (knownZero knownOne : IA64Slot.Word) (host : Host) (abi : Abi) (site : Nat) (tb : TbContext)
    (legal : encoding form low high index) :
    let raw := FullDecodeSpec.slotBits low high index
    let i := referenceDecoded raw ip index
    let qp := raw.extractLsb' 0 6
    PredicateSound knownZero knownOne qp (runtimePredicate s) →
    EntryFacts s i {c with stopAfter := templateAddStop (FullDecodeSpec.templateBits low) index} →
    let wire := decodedWire form low high ip index
    let emittedQp := wire.extractLsb' 218 6
    let ops := emittedBody emittedQp (cachedPredicate knownZero knownOne emittedQp)
    let slot := realSlot (projectedSlot wire).ri
    let reference := realSlot i.ri
    wire.getLsbD 394 = true ∧
    sourceSlotPublication host abi site s.control ⟨(projectedSlot wire).ip, slot.number⟩
        slot c ops tb.options =
      referenceSlotPublication abi site s.control i.ip reference c
        (expectedBody qp (cachedPredicate knownZero knownOne qp)) tb.options ∧
    sourceTerminal host abi (site + 4) c.trackSuppression tb =
      referenceTerminal abi (site + 4) c.trackSuppression tb ∧
    executedMasks (runtimePredicate s) false ops =
      (if IA64Tcg.SDM.qualified s.data qp.toFin then [0x0f] else []) ∧
    emittedSlot s (projectedSlot wire) (sourceOutcome s ops)
        {c with stopAfter := FullDecodeImplementation.cStop (FullDecodeSpec.templateBits low) index} =
      referenceSlot s i (referenceOutcome s qp)
        {c with stopAfter := templateAddStop (FullDecodeSpec.templateBits low) index} := by
  dsimp
  intro sound entry
  obtain ⟨allocated, body, masks, control⟩ :=
    bundleFenceRefines form low high ip index s c knownZero knownOne legal sound entry
  refine ⟨allocated, ?_, terminalPublication host abi (site + 4) c.trackSuppression tb, masks, control⟩
  rw [projectedSlot_matches form low high ip index legal, body]
  simpa only [emittedBody_matches] using
    (slotPublication host abi site s.control ip (realSlot (Fin.ofNat' 3 index.toNat)) c
      ((FullDecodeSpec.slotBits low high index).extractLsb' 0 6) _ tb.options)

namespace Stream

open IA64GenericBookkeeping (GenericIR TcgValue moveIR andIR orIR xorIR)

inductive Label where
  | predicate | debug | history | suppression | natKey
  | serializedHistory | serializedSuppression | faultRI64 | faultRI32
  deriving DecidableEq

abbrev IR := GenericIR Label

def clearRI : List IR := [.andI64 .psr .psr (.literal (~~~(3#64 <<< 41#64)))]

def sourceWritesAt (historyLabel : Label) : Effect → List IR
  | .write .psr (.band (.input .psr) (.literal bits)) => andIR .psr .psr bits
  | .write .psr (.bor (.input .psr) (.literal bits)) => orIR .psr .psr bits
  | .write .psr (.bxor (.input .psr) (.literal bits)) => xorIR .psr .psr bits
  | .write .ip (.literal dest) => moveIR .ip (.literal dest)
  | .write .history (.literal ip) => [.stI64 (.literal ip) .iipa]
  | .ifNonzero (.band (.input .psr) (.literal mask)) action =>
      andIR (.guard historyLabel) .psr mask ++
      [.brcondI64 false (.guard historyLabel) 0 historyLabel] ++
      sourceWritesAt historyLabel action ++ [.setLabel historyLabel]
  | .sequence left right => sourceWritesAt historyLabel left ++ sourceWritesAt historyLabel right
  | _ => []

abbrev sourceWrites := sourceWritesAt .history

def referenceRI (known : Option IA64Slot.Word) (slot : IA64Slot.Word) : List IR :=
  match known with
  | some old =>
      if old = slot then [] else [.xorI64 .psr .psr (.literal ((old ^^^ slot) <<< 41#64))]
  | none => clearRI ++
      if slot = 0 then [] else [.orI64 .psr .psr (.literal (slot <<< 41#64))]

theorem plainMasks :
    IA64GenericBookkeeping.plainAndMask (~~~(3#64 <<< 41#64)) ∧
    IA64GenericBookkeeping.plainAndMask (1#64 <<< 13#64) ∧
    IA64GenericBookkeeping.plainAndMask (1#64 <<< 24#64) ∧
    IA64GenericBookkeeping.plainAndMask (0x28e000000000#64) := by
  unfold IA64GenericBookkeeping.plainAndMask
  decide

theorem trackedRIMatches (known : Option IA64Slot.Word) (slot : Slot)
    (oldLegal : ∀ x, known = some x → x < 256#64) :
    sourceWrites (emitRI known slot.number) = referenceRI known slot.number := by
  cases known with
  | none => cases slot <;> rfl
  | some old =>
      have h := oldLegal old rfl
      by_cases same : old = slot.number
      · simp [emitRI, referenceRI, same, sourceWritesAt]
      · have nonzero : ((old ^^^ slot.number) <<< 41#64) ≠ 0 := by
          cases slot <;> simp only [Slot.number] at same ⊢ <;> bv_decide
        rw [emitRI, referenceRI, if_neg same, if_neg same]
        change xorIR .psr .psr ((old ^^^ slot.number) <<< 41#64) = _
        rw [xorIR, if_neg nonzero]

def referenceHistoryAt (historyLabel : Label) (known : Option Bool) (record : Bool) (bundle : IA64Slot.Word) : List IR :=
  let store := GenericIR.stI64 (.literal (bundle &&& ~~~15#64)) .iipa
  if !record then []
  else match known with
  | some true => [store]
  | some false => []
  | none => [.andI64 (.guard historyLabel) .psr (.literal (1#64 <<< 13#64)),
             .brcondI64 false (.guard historyLabel) 0 historyLabel, store, .setLabel historyLabel]

abbrev referenceHistory := referenceHistoryAt .history

theorem historyAtMatches (historyLabel : Label) (known : Option Bool) (record track : Bool) (bundle : IA64Slot.Word) :
    sourceWritesAt historyLabel (emitSuccess known record track bundle) = referenceHistoryAt historyLabel known record bundle := by
  cases known with
  | none => cases record <;> cases track <;> rfl
  | some v => cases v <;> cases record <;> cases track <;> rfl

abbrev historyMatches := historyAtMatches .history

def beforeCallsAt (suppressionLabel : Label) (guardAnd : TcgValue Label → IA64Slot.Word → List IR)
    (calls : List Publication) : List IR :=
  calls.flatMap fun c =>
    let ops := c.ops.map GenericIR.generic
    match c.guard with
    | .always => ops
    | .debugEnabled =>
        guardAnd (.guard .debug) (1#64 <<< 24#64) ++
          [.brcondI64 false (.guard .debug) 0 .debug] ++ ops ++ [.setLabel .debug]
    | .savedSuppression =>
        [.ldI64 (.guard suppressionLabel) .savedSuppression,
         .brcondI64 false (.guard suppressionLabel) 0 suppressionLabel] ++ ops ++ [.setLabel suppressionLabel]

abbrev beforeCalls := beforeCallsAt .suppression

def cGuardAnd (dst : TcgValue Label) (mask : IA64Slot.Word) : List IR := andIR dst .psr mask

def guardAnd (dst : TcgValue Label) (mask : IA64Slot.Word) : List IR :=
  [.andI64 dst .psr (.literal mask)]

theorem beforeCallsAtMatches (suppressionLabel : Label) (calls : List Publication) :
    beforeCallsAt suppressionLabel cGuardAnd calls = beforeCallsAt suppressionLabel guardAnd calls := by
  have debug : cGuardAnd (.guard .debug) (1#64 <<< 24#64) =
      guardAnd (.guard .debug) (1#64 <<< 24#64) :=
    IA64GenericBookkeeping.andIR_plain _ _ _ plainMasks.2.2.1
  unfold beforeCallsAt
  rw [debug]

abbrev beforeCallsMatches := beforeCallsAtMatches .suppression

def bodyOps (ops : List Op) : List IR :=
  ops.map fun op => match op with
    | .mb tag mask => .mb tag mask
    | .brcondEqI64 pr value => .brcondI64 false (.pr pr.toFin) value .predicate
    | .setLabel => .setLabel .predicate

def capture (track : Bool) : List IR :=
  if track then
    [.andI64 (.suppression 0) .psr (.literal 0x28e000000000#64),
     .stI64 (.suppression 0) .savedSuppression]
  else []

def sourceCapture (track : Bool) : List IR :=
  if track then
    cGuardAnd (.suppression 0) 0x28e000000000#64 ++
      [.stI64 (.suppression 0) .savedSuppression]
  else []

theorem captureMatches (track : Bool) : sourceCapture track = capture track := by
  simp [sourceCapture, capture, cGuardAnd,
    IA64GenericBookkeeping.andIR_plain _ _ _ plainMasks.2.2.2]

def referenceAdvance (bundle : IA64Slot.Word) (slot : Slot) : List IR :=
  let next := SDM.successor bundle slot false
  if slot = .third then
    referenceRI (some slot.number) next.slot ++ [.movI64 .ip (.literal next.bundle)]
  else referenceRI (some slot.number) next.slot

theorem advanceMatches (bundle : IA64Slot.Word) (slot : Slot) :
    sourceWrites (emitAdvance (some slot.number) bundle slot false) =
      referenceAdvance bundle slot := by cases slot <;> rfl

def prepareExit (nextGroup : Bool) (nextSlot : IA64Slot.Word) : List IR :=
  [.st8I32 (if nextGroup then 1 else 0) .groupStart,
   .stI32 (nextSlot.truncate 32) .faultSlot]

def terminalOps (terminal : Terminal) (nextGroup : Bool) (next : Address)
    (destination : IA64Slot.Word) : List IR :=
  match terminal with
  | .continuation => []
  | .linear ops => prepareExit nextGroup next.slot ++ clearRI ++
      [.movI64 .ip (.literal destination)] ++ ops.map GenericIR.generic
  | .natKeyCheck nonzero direct lookup => prepareExit nextGroup next.slot ++ clearRI ++
      [.movI64 .ip (.literal destination),
       .orI64 (.guard .natKey) (.nat 0) (.nat 1),
       .brcondI64 nonzero (.guard .natKey) 0 .natKey] ++
      direct.map GenericIR.generic ++ [.setLabel .natKey] ++ lookup.map GenericIR.generic

def sourcePrefix (p : SlotPublication) (slot : Slot) (c : Context) : List IR :=
  sourceWrites (emitRI c.knownRI slot.number) ++
    beforeCalls cGuardAnd p.beforeBody ++ sourceCapture c.trackSuppression

def referencePrefix (p : SlotPublication) (slot : Slot) (c : Context) : List IR :=
  referenceRI c.knownRI slot.number ++ beforeCalls guardAnd p.beforeBody ++ capture c.trackSuppression

theorem prefixMatches (p : SlotPublication) (slot : Slot) (c : Context)
    (cache : ∀ ri, c.knownRI = some ri → ri < 256#64) :
    sourcePrefix p slot c = referencePrefix p slot c := by
  simp only [sourcePrefix, referencePrefix, trackedRIMatches _ _ cache, beforeCallsMatches,
    captureMatches]

def sourcePost (p : SlotPublication) (bundle : IA64Slot.Word) (slot : Slot) (c : Context)
    (terminal : Terminal) (destination : IA64Slot.Word) : List IR :=
  let next := SDM.successor bundle slot false
  sourceWrites (emitSuccess c.knownIC c.record c.trackSuppression bundle) ++
    beforeCalls cGuardAnd p.afterBody ++ sourceWrites (emitAdvance (some slot.number) bundle slot false) ++
    (if c.trackSuppression then prepareExit c.stopAfter next.slot ++ p.slotExit.map GenericIR.generic
     else terminalOps terminal c.stopAfter next destination)

def referencePost (p : SlotPublication) (bundle : IA64Slot.Word) (slot : Slot) (c : Context)
    (terminal : Terminal) (destination : IA64Slot.Word) : List IR :=
  let next := SDM.successor bundle slot false
  referenceHistory c.knownIC c.record bundle ++
    beforeCalls guardAnd p.afterBody ++ referenceAdvance bundle slot ++
    (if c.trackSuppression then prepareExit c.stopAfter next.slot ++ p.slotExit.map GenericIR.generic
     else terminalOps terminal c.stopAfter next destination)

theorem postMatches (p : SlotPublication) (bundle : IA64Slot.Word) (slot : Slot) (c : Context)
    (terminal : Terminal) (destination : IA64Slot.Word) :
    sourcePost p bundle slot c terminal destination = referencePost p bundle slot c terminal destination := by
  simp only [sourcePost, referencePost, historyMatches, advanceMatches, beforeCallsMatches]

def sourceSlot (p : SlotPublication) (bundle : IA64Slot.Word) (slot : Slot)
    (c : Context) (terminal : Terminal) (destination : IA64Slot.Word) : List IR :=
  sourcePrefix p slot c ++ bodyOps p.body ++ sourcePost p bundle slot c terminal destination

def referenceStream (p : SlotPublication) (bundle : IA64Slot.Word) (slot : Slot)
    (c : Context) (terminal : Terminal) (destination : IA64Slot.Word) : List IR :=
  referencePrefix p slot c ++ bodyOps p.body ++ referencePost p bundle slot c terminal destination

theorem streamMatches (publication : SlotPublication) (bundle : IA64Slot.Word)
    (slot : Slot) (c : Context) (terminal : Terminal) (destination : IA64Slot.Word)
    (cache : ∀ ri, c.knownRI = some ri → ri < 256#64) :
    sourceSlot publication bundle slot c terminal destination =
      referenceStream publication bundle slot c terminal destination := by
  simp only [sourceSlot, referenceStream, prefixMatches _ _ _ cache, postMatches]

theorem completeFenceStream {α : Type} (form : Form)
    (low high ip : IA64Slot.Word) (index : BitVec 2) (s : Joined α) (context : Context)
    (cachedRI : Option (BitVec 8)) (knownZero knownOne : IA64Slot.Word)
    (host : Host) (abi : Abi) (site : Nat) (tb : TbContext) (pcNext : IA64Slot.Word)
    (legal : encoding form low high index) :
    let raw := FullDecodeSpec.slotBits low high index
    let i := referenceDecoded raw ip index
    let qp := raw.extractLsb' 0 6
    let c := {context with knownRI := cachedRI.map (fun v : BitVec 8 => v.zeroExtend 64)}
    let template := FullDecodeSpec.templateBits low
    let sourceCtx := {c with stopAfter := FullDecodeImplementation.cStop template index}
    let referenceCtx := {c with stopAfter := templateAddStop template index}
    PredicateSound knownZero knownOne qp (runtimePredicate s) →
    EntryFacts s i referenceCtx →
    let wire := decodedWire form low high ip index
    let src := projectedSlot wire
    let srcSlot := realSlot src.ri
    let refSlot := realSlot i.ri
    let emittedQp := wire.extractLsb' 218 6
    let ops := emittedBody emittedQp (cachedPredicate knownZero knownOne emittedQp)
    let sourcePublication := sourceSlotPublication host abi site s.control ⟨src.ip, srcSlot.number⟩
      srcSlot sourceCtx ops tb.options
    let refPublication := referenceSlotPublication abi site s.control i.ip refSlot referenceCtx
      (expectedBody qp (cachedPredicate knownZero knownOne qp)) tb.options
    wire.getLsbD 394 = true ∧
    sourceSlot sourcePublication src.ip srcSlot sourceCtx
      (sourceTerminal host abi (site + 4) c.trackSuppression tb) pcNext =
      referenceStream refPublication i.ip refSlot referenceCtx
        (referenceTerminal abi (site + 4) c.trackSuppression tb) pcNext ∧
    executedMasks (runtimePredicate s) false ops =
      (if IA64Tcg.SDM.qualified s.data qp.toFin then [0x0f] else []) ∧
    emittedSlot s src (sourceOutcome s ops) sourceCtx =
      referenceSlot s i (referenceOutcome s qp) referenceCtx := by
  dsimp
  intro sound entry
  let c := {context with knownRI := cachedRI.map (fun v : BitVec 8 => v.zeroExtend 64)}
  have cache : ∀ ri, c.knownRI = some ri → ri < 256#64 := by
    cases cachedRI with
    | none => simp [c]
    | some v =>
        intro ri h
        have h := Option.some.inj h
        rw [← h]
        bv_decide
  have stop := IA64Add.emittedStop_matches (FullDecodeSpec.templateBits low) index legal.1
  have decode := projectedSlot_matches form low high ip index legal
  have scope := bundleFencePublication form low high ip index s
    {c with stopAfter := templateAddStop (FullDecodeSpec.templateBits low) index}
    knownZero knownOne host abi site tb legal sound entry
  obtain ⟨allocated, publication, terminal, masks, control⟩ := scope
  refine ⟨allocated, ?_, masks, control⟩
  rw [stop, publication, decode, terminal]
  exact streamMatches _ _ _ _ _ _ cache

abbrev mfStream {α : Type} := @completeFenceStream α .mf
abbrev mfAStream {α : Type} := @completeFenceStream α .mfA

end Stream

end IA64FenceEmission
