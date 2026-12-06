/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.ScalarPublication

open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)

inductive StoreOp where
  | localOp (op : LoadOp)
  | brcondNatTstEqI64 (isBase : Bool) (bank : Nat) (mask : Word)
  | setNatLabel (isBase : Bool)
  | movStoreValueI64 (input : Reg64)
  | memory (op : NativeOp)
  deriving DecidableEq

def cStoreNat (host : Host) (abi : Abi) (site : Nat) (p : Position) (r : Reg)
    (known : KnownNaT) (isBase : Bool) : List StoreOp :=
  if known = .clear then []
  else
    let raise := [.mov .ip (.imm p.address)] ++
      (IA64GenericTail.cEmitHelper host abi site (.raiseNaT (1#64 <<< 33#64) (ipWithSlot p))).map LoadOp.check
    if known = .set then raise.map .localOp
    else [.brcondNatTstEqI64 isBase (r.val / 64) (oneBit r)] ++ raise.map .localOp ++ [.setNatLabel isBase]

def storeNat (abi : Abi) (site : Nat) (p : Position) (r : Reg)
    (known : KnownNaT) (isBase : Bool) : List StoreOp :=
  let invoke := (IA64GenericTail.emitHelper abi site (.raiseNaT 0x200000000 (ipWithSlot p))).map LoadOp.check
  let trap := ([LoadOp.mov .ip (.imm p.address)] ++ invoke).map StoreOp.localOp
  match known with
  | .clear => []
  | .set => trap
  | .unknown => [.brcondNatTstEqI64 isBase (r.val / 64) (oneBit r)] ++ trap ++ [.setNatLabel isBase]

theorem storeNatMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (r : Reg)
    (known : KnownNaT) (isBase : Bool) :
    cStoreNat host abi site p r known isBase = storeNat abi site p r known isBase := by
  cases known <;> simp [cStoreNat, storeNat, IA64GenericTail.helperPublication] <;> rfl

def cStoreChecks (host : Host) (abi : Abi) (site : Nat) (p : Position) (w : Width)
    (o : LoadOptions) : List StoreOp :=
  let debugCall := syncIP p ++ (cMemoryFault host abi site .debug (.memoryAddress 0)
    (BitVec.ofNat 32 w.bytes) (1#64 <<< 33#64) (ipWithSlot p)).map LoadOp.check
  let debugOps := if o.debug.dynamic then [.and (.masked .debug) .psr (.imm (1#64 <<< 24#64)),
    .brcondEq (.masked .debug) (.imm 0) .debug] ++ debugCall ++ [.label .debug]
    else if o.debug.enabled then debugCall else []
  let alignOps := if w.bytes ≤ 1 then [] else
    alignGuard w o.extractNaturalMask ++ syncIP p ++
      (cMemoryFault host abi (site + 1) .alignment (.memoryAddress 0) (cAlignInfo w)
        (1#64 <<< 33#64) (ipWithSlot p)).map LoadOp.check ++ [.label .align]
  (debugOps ++ alignOps).map .localOp

def storeChecks (abi : Abi) (site : Nat) (p : Position) (w : Width) (o : LoadOptions) :
    List StoreOp :=
  let debugCall := syncIP p ++ (expectedMemoryFault abi site .debug (.memoryAddress 0)
    (BitVec.ofNat 32 w.bytes) 0x200000000 (ipWithSlot p)).map LoadOp.check
  let debugOps := if o.debug.dynamic then [.and (.masked .debug) .psr (.imm 0x1000000),
    .brcondEq (.masked .debug) (.imm 0) .debug] ++ debugCall ++ [.label .debug]
    else if o.debug.enabled then debugCall else []
  let alignOps := if w = .w1 then [] else
    alignGuard w o.extractNaturalMask ++ syncIP p ++
      (expectedMemoryFault abi (site + 1) .alignment (.memoryAddress 0) (alignInfo w)
        0x200000000 (ipWithSlot p)).map LoadOp.check ++ [.label .align]
  (debugOps ++ alignOps).map .localOp

theorem storeChecksMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (w : Width)
    (o : LoadOptions) :
    cStoreChecks host abi site p w o = storeChecks abi site p w o := by
  cases w <;> simp only [cStoreChecks, storeChecks, memoryFaultTyped, Width.bytes] <;> rfl

def storeWriteback (s : Store) (o : LoadOptions) : List StoreOp :=
  if s.base = 0 then []
  else match s.update with
  | none => []
  | some offset =>
      (if offset = 0 then [LoadOp.mov (.gr s.base) .address]
       else [.add (.gr s.base) .address (.imm offset)]).map .localOp ++
      (dirty o s.base).map .localOp

def sourceNaT (s : Store) (o : LoadOptions) : KnownNaT :=
  if s.source ≠ 0 ∧ s.source = s.base ∧ o.knownPredicate = some true then .clear
  else o.knownNaT s.source

def cStoreBody (host : Host) (abi : Abi) (site : Nat) (p : Position) (s : Store)
    (o : LoadOptions) (releaseMask : BitVec 8) : List StoreOp :=
  [.localOp (.mov .address (grRef s.base))] ++
    cStoreNat host abi site p s.base (o.knownNaT s.base) true ++
    cStoreNat host abi (site + 1) p s.source (sourceNaT s o) false ++ [.movStoreValueI64 (grRef s.source)] ++
    cStoreChecks host abi (site + 2) p s.width o ++
    ((explicitMB releaseMask).map (fun op => NativeOp.access (.scalar op))).map .memory ++
    ((cProbe host abi (site + 4) o.native.virtualAddress o.native.merced s.width o.native.caps).map
      NativeOp.probe).map .memory ++
    ((cAlatWrappedStore host abi (site + 5) o.native.fullAlat s.width o.plumbing).map
      NativeOp.access).map .memory ++
    storeWriteback s o

def storeBody (abi : Abi) (site : Nat) (p : Position) (s : Store) (o : LoadOptions) : List StoreOp :=
  [.localOp (.mov .address (grRef s.base))] ++
    storeNat abi site p s.base (o.knownNaT s.base) true ++
    storeNat abi (site + 1) p s.source (sourceNaT s o) false ++ [.movStoreValueI64 (grRef s.source)] ++
    storeChecks abi (site + 2) p s.width o ++
    (if s.release then [.memory (.access (.scalar (.mb 0 0x2c)))] else []) ++
    ((expectedProbe abi (site + 4) o.native.virtualAddress o.native.merced s.width o.native.caps).map
      NativeOp.probe).map .memory ++
    ((alatWrappedStore abi (site + 5) o.native.fullAlat s.width o.plumbing).map
      NativeOp.access).map .memory ++
    storeWriteback s o

theorem storeBodyMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (s : Store)
    (o : LoadOptions) :
    cStoreBody host abi site p s o (if s.release then 0x2c#8 else 0#8) = storeBody abi site p s o := by
  cases rel : s.release <;>
    simp [cStoreBody, storeBody, storeNatMatches, storeChecksMatches, explicitMB,
      probePublication, alatStorePublication, rel]


open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (sourceSlotPublication referenceSlotPublication)
open IA64Add (Context)

def cIssueStore (host : Host) (abi : Abi) (site : Nat) (p : Position) (s : Store)
    (o : LoadOptions) (cache : FrameCache) (mask : BitVec 8) : List StoreOp :=
  if o.knownPredicate = some false then []
  else
    let dynamic := hasDynamicPredicate s.qp o.knownPredicate
    let commit := o.knownPredicate == some true
    let base := if s.update.isSome then (cFrame host abi site p s.base .frameBase commit cache).1 else []
    let prefixOps := if dynamic then [LoadOp.brcondEq (.predicate s.qp) (.imm 0) .predicate] else []
    (prefixOps ++ base).map .localOp ++ cStoreBody host abi (site + 1) p s o mask ++
      (if dynamic then [.localOp (.label .predicate)] else [])

def issueStore (abi : Abi) (site : Nat) (p : Position) (s : Store)
    (o : LoadOptions) (cache : FrameCache) : List StoreOp :=
  if o.knownPredicate = some false then []
  else
    let commit := o.knownPredicate == some true
    let base := if s.update.isSome then (frame abi site p s.base .frameBase commit cache).1 else []
    let body := base.map StoreOp.localOp ++ storeBody abi (site + 1) p s o
    if hasDynamicPredicate s.qp o.knownPredicate then
      [.localOp (.brcondEq (.predicate s.qp) (.imm 0) .predicate)] ++ body ++ [.localOp (.label .predicate)]
    else body

theorem issueStoreMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (s : Store)
    (o : LoadOptions) (cache : FrameCache) :
    cIssueStore host abi site p s o cache (if s.release then 0x2c#8 else 0#8) =
      issueStore abi site p s o cache := by
  by_cases quiet : o.knownPredicate = some false
  · simp [cIssueStore, issueStore, quiet]
  · have body := storeBodyMatches host abi (site + 1) p s o
    cases dynamic : hasDynamicPredicate s.qp o.knownPredicate <;>
      simp [cIssueStore, issueStore, quiet, dynamic, frameMatches, body]

def plainStore (p : Encoded.Plan) : Option Store :=
  match p.scalar with
  | .load _ => none
  | .store s => some s

-- The byte-fill optimization is emitted by the later br.cloop slot.
-- The ordinary store slot uses the raw candidate even when that route is eligible.
def cDecodedStore (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (o : LoadOptions) (cache : FrameCache) : Option (List StoreOp) := do
  let p ← Encoded.tags.findSome? (Encoded.sourceCandidate s)
  let st ← plainStore p
  let opts := {o with plumbing := {o.plumbing with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}}
  some (cIssueStore host abi site (positionOf s) st opts cache p.explicitBefore)

def decodedStore (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (o : LoadOptions) (cache : FrameCache) : Option (List StoreOp) := do
  let p ← Encoded.tags.findSome? (Encoded.architecturalCandidate s)
  let st ← plainStore p
  let opts := {o with plumbing := {o.plumbing with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}}
  some (issueStore abi site (positionOf s) st opts cache)

theorem decodedStoreMatches (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (o : LoadOptions) (cache : FrameCache) :
    cDecodedStore host abi site s o cache = decodedStore abi site s o cache := by
  unfold cDecodedStore decodedStore
  have candidates : Encoded.sourceCandidate s = Encoded.architecturalCandidate s :=
    funext (Encoded.candidatesMatch s)
  rw [candidates]
  cases selected : Encoded.tags.findSome? (Encoded.architecturalCandidate s) with
  | none => rfl
  | some p =>
    obtain ⟨tag, _, recognized⟩ := List.exists_of_findSome?_eq_some selected
    unfold Encoded.architecturalCandidate at recognized
    split at recognized
    · injection recognized with eq
      subst p
      cases tag <;>
        simp [plainStore, Encoded.architecturalPlan, Encoded.isStore, Encoded.width, Encoded.isRelease]
      all_goals exact issueStoreMatches _ _ _ _ _ _ _
    · contradiction

inductive PublishedStoreOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | operation (op : StoreOp)
  deriving DecidableEq

def cStoreSlot (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : IA64FenceEmission.TbContext) (pcNext : Word) :
    Option (List PublishedStoreOp) := do
  let c := lookupContext s ctx ri true
  let issued ← cDecodedStore host abi (site + 5) s (loadControls s c z o opts) cache
  let slot := slotRI s.index
  let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
  let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
  let post := IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext
  return (IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++
    issued.map .operation ++ post.map .control

def storeSlot (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : IA64FenceEmission.TbContext) (pcNext : Word) :
    Option (List PublishedStoreOp) := do
  let c := lookupContext s ctx ri false
  let issued ← decodedStore abi (site + 5) s (loadControls s c z o opts) cache
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let post := IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext
  return (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++
    issued.map .operation ++ post.map .control

theorem storeSlotMatches (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : IA64FenceEmission.TbContext) (pcNext : Word)
    (valid : FullDecodeSpec.validTemplate (FullDecodeSpec.templateBits s.low) = true)
    (_abi : abi.pointer64 = true)
    (_entrySize : 0 < opts.native.caps.entryBytes ∧ opts.native.caps.entryBytes < 2 ^ 64) :
    cStoreSlot host abi site s state ctx ri z o opts cache tb pcNext =
      storeSlot abi site s state ctx ri z o opts cache tb pcNext := by
  have stop := IA64Add.emittedStop_matches (FullDecodeSpec.templateBits s.low) s.index valid
  have context := show lookupContext s ctx ri true = lookupContext s ctx ri false by
    simp [lookupContext, stop]
  have rt : ∀ value, (lookupContext s ctx ri false).knownRI = some value → value < 256#64 := by
    cases ri with
    | none => simp [lookupContext]
    | some x =>
      intro value fact
      have hx := Option.some.inj fact
      rw [← hx]
      bv_decide
  simp only [cStoreSlot, storeSlot, context, decodedStoreMatches, IA64SystemM24.publicationFor,
    IA64FenceEmission.terminalPublication]
  cases emitted : decodedStore abi (site + 5) s
      (loadControls s (lookupContext s ctx ri false) z o opts) cache with
  | none => rfl
  | some issued =>
    simp only [IA64FenceEmission.Stream.postMatches]
    rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

end TcgMemory.ScalarPublication

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation

inductive StoreOpcode where
  | st1 | st2 | st4 | st8 | st1rel | st2rel | st4rel | st8rel

def storeTag : StoreOpcode → Tag
  | .st1 => .st1
  | .st1rel => .st1rel
  | .st2 => .st2
  | .st4 => .st4
  | .st8 => .st8
  | .st2rel => .st2rel
  | .st4rel => .st4rel
  | .st8rel => .st8rel

def legalStore (k : StoreOpcode) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (cForm (storeTag k))
    s.low s.high s.index

private theorem storeModeUnique (k : StoreOpcode) (tag : Tag) (raw : Slot)
    (store : matchesMode (storeTag k) raw) (other : matchesMode tag raw) :
    tag = storeTag k := by
  cases k <;> cases tag <;> first | rfl |
    simp only [matchesMode, storeTag, isStore, isRelease, sizeCode, width, if_false, if_true] at store other
    bv_decide

theorem allocatedStorePlan (k : StoreOpcode) (s : SlotInput) (legal : legalStore k s) :
    tags.findSome? (architecturalCandidate s) = some (architecturalPlan s (storeTag k)) := by
  obtain ⟨valid, index, unit, opcode⟩ := legal
  have scope : inScope (raw s) := by
    cases k <;> simp only [aEncoding, cForm, storeTag] at opcode <;>
      unfold inScope <;> simp only [raw] <;> bv_decide
  have slot : validMemorySlot s := by
    refine ⟨valid, index, ?_⟩
    cases k <;> exact unit
  have mode : matchesMode (storeTag k) (raw s) := by
    cases k <;> simp only [aEncoding, cForm, storeTag] at opcode <;>
      simp only [matchesMode, storeTag, isStore, isRelease, width, sizeCode, if_true, if_false, raw] <;> bv_decide
  have matchTag : architecturalCandidate s (storeTag k) = some (architecturalPlan s (storeTag k)) := by
    simp [architecturalCandidate, scope, slot, mode]
  have noneOthers (tag : Tag) (distinct : tag ≠ storeTag k) : architecturalCandidate s tag = none := by
    have notMode : ¬ matchesMode tag (raw s) := fun h => distinct (storeModeUnique k tag (raw s) mode h)
    simp [architecturalCandidate, notMode]
  have member : storeTag k ∈ tags := by cases k <;> simp [tags, storeTag]
  exact onlySelected tags _ _ _ member matchTag noneOthers

end TcgMemory.Encoded

namespace TcgMemory.ScalarPublication

open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64Add (Context)

theorem wholeStore (k : Encoded.StoreOpcode) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : LoadOptions) (cache : FrameCache) (tb : IA64FenceEmission.TbContext)
    (pcNext : Word) (legal : Encoded.legalStore k s) (abi64 : abi.pointer64 = true)
    (entrySize : 0 < opts.native.caps.entryBytes ∧ opts.native.caps.entryBytes < 2 ^ 64) :
    cStoreSlot host abi site s state ctx ri z o opts cache tb pcNext =
      storeSlot abi site s state ctx ri z o opts cache tb pcNext ∧
    (storeSlot abi site s state ctx ri z o opts cache tb pcNext).isSome = true := by
  refine ⟨storeSlotMatches host abi site s state ctx ri z o opts cache tb pcNext legal.1 abi64 entrySize, ?_⟩
  have active := Encoded.allocatedStorePlan k s legal
  cases k <;> simp [storeSlot, decodedStore, active, Encoded.storeTag, Encoded.architecturalPlan,
    Encoded.isStore, Encoded.width, plainStore]

abbrev st1Publication := wholeStore .st1
abbrev st1relPublication := wholeStore .st1rel
abbrev st2Publication := wholeStore .st2
abbrev st4Publication := wholeStore .st4
abbrev st8Publication := wholeStore .st8
abbrev st2relPublication := wholeStore .st2rel
abbrev st4relPublication := wholeStore .st4rel
abbrev st8relPublication := wholeStore .st8rel

end TcgMemory.ScalarPublication
