/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.ScalarPublication

open IA64HelperEmitters (Host Metadata Wrapper Operand)
open IA64GenericTail (Abi Operation Ref)

inductive FaultKind where
  | debug | alignment
  deriving DecidableEq

def memoryFaultWrapper (host : Host) : FaultKind → Wrapper
  | .debug => IA64HelperEmitters.compiled_data_debug host
  | .alignment => IA64HelperEmitters.compiled_check_alignment host

def memoryFaultInfo : FaultKind → Metadata
  | .debug => ⟨"helper_info_data_debug", "helper_data_debug",
      "void (CPUArchState *, uint64_t, uint32_t, uint64_t, uint64_t)", "data_debug", 148784, 2⟩
  | .alignment => ⟨"helper_info_check_alignment", "helper_check_alignment",
      "void (CPUArchState *, uint64_t, uint32_t, uint64_t, uint64_t)", "check_alignment", 148784, 2⟩

def faultRefs (addr : Ref) (len : BitVec 32) (access ipSlot : Word) : List Ref :=
  [.env, addr, .i32 len, .i64 access, .i64 ipSlot]

def cMemoryFault (host : Host) (abi : Abi) (site : Nat) (kind : FaultKind)
    (addr : Ref) (len : BitVec 32) (access ipSlot : Word) : List Operation :=
  let wrap := memoryFaultWrapper host kind
  let input := fun x : Operand =>
    IA64GenericTail.Operand.mk x.conversion ((faultRefs addr len access ipSlot)[x.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrap.result.map input).toList (wrap.inputs.map input) wrap.metadata

def expectedMemoryFault (abi : Abi) (site : Nat) (kind : FaultKind)
    (addr : Ref) (len : BitVec 32) (access ipSlot : Word) : List Operation :=
  IA64GenericTail.appendCall abi site []
    [⟨.ptr, .env⟩, ⟨.i64, addr⟩, ⟨.i32, .i32 len⟩, ⟨.i64, .i64 access⟩, ⟨.i64, .i64 ipSlot⟩]
    (memoryFaultInfo kind)

theorem memoryFaultTyped (host : Host) (abi : Abi) (site : Nat) (kind : FaultKind)
    (addr : Ref) (len : BitVec 32) (access ipSlot : Word) :
    cMemoryFault host abi site kind addr len access ipSlot =
      expectedMemoryFault abi site kind addr len access ipSlot := by
  cases host <;> cases kind <;> simp only [cMemoryFault, IA64GenericTail.callPublication] <;> rfl

inductive KnownNaT where
  | clear | set | unknown
  deriving DecidableEq

inductive Label where
  | predicate | frameDest | frameBase | nat | debug | align
  deriving DecidableEq

inductive Reg64 where
  | gr (r : Reg)
  | nat (word : Nat)
  | dirty (word : Nat)
  | ip | psr | address | increment | baseNaT | incrementNaT
  | result | newNaT | clearedBaseNaT | setBaseNaT
  | predicate (index : Pred)
  | masked (id : Label)
  | imm (value : Word)
  deriving DecidableEq

inductive LoadOp where
  | mov (dst src : Reg64)
  | and (dst left right : Reg64)
  | extract (dst src : Reg64) (low length : Nat)
  | add (dst left right : Reg64)
  | or (dst left right : Reg64)
  | shr (dst src : Reg64) (amount : Nat)
  | movcondTstNe (dst lhs rhs set clear : Reg64)
  | brcondEq (lhs rhs : Reg64) (target : Label)
  | brcondTstEq (lhs rhs : Reg64) (target : Label)
  | ldCfmSof (temp : Label)
  | brcondCfmGtu (temp : Label) (limit : BitVec 32) (target : Label)
  | storeFaultSlot (slot : BitVec 32)
  | label (target : Label)
  | check (op : Operation)
  | memory (target : Reg) (op : NativeOp)
  deriving DecidableEq

def oneBit (r : Reg) : Word := (1 : Word) <<< (r.val % 64)
def natRef (r : Reg) : Reg64 := .nat (r.val / 64)
def grRef (r : Reg) : Reg64 := if r = 0 then .imm 0 else .gr r

structure Position where
  address : Word
  raw : Word
  slot : Fin 3

def slotArgument (p : Position) : BitVec 32 := BitVec.ofNat 32 p.slot.val
def ipWithSlot (p : Position) : Word := p.address ||| BitVec.ofNat 64 p.slot.val

def syncIP (p : Position) : List LoadOp :=
  [.mov .ip (.imm (p.address &&& ~~~15#64)), .storeFaultSlot (slotArgument p)]

def cNatCheck (host : Host) (abi : Abi) (site : Nat) (p : Position) (base : Reg)
    (known : KnownNaT) : List LoadOp :=
  if known = .clear then []
  else
    let fault := [.mov .ip (.imm p.address)] ++
      (IA64GenericTail.cEmitHelper host abi site (.raiseNaT (1#64 <<< 34#64) (ipWithSlot p))).map LoadOp.check
    if known = .set then fault
    else [.brcondTstEq (natRef base) (.imm (oneBit base)) .nat] ++ fault ++ [.label .nat]

def natCheck (abi : Abi) (site : Nat) (p : Position) (base : Reg) : KnownNaT → List LoadOp
  | .clear => []
  | known =>
    let fault := [.mov .ip (.imm p.address)] ++
      (IA64GenericTail.emitHelper abi site (.raiseNaT 0x400000000 (ipWithSlot p))).map LoadOp.check
    match known with
    | .set => fault
    | .unknown => [.brcondTstEq (natRef base) (.imm (oneBit base)) .nat] ++ fault ++ [.label .nat]
    | .clear => []

theorem natCheckMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (base : Reg) (known : KnownNaT) :
    cNatCheck host abi site p base known = natCheck abi site p base known := by
  cases known <;> simp [cNatCheck, natCheck, IA64GenericTail.helperPublication] <;> rfl

structure DebugOptions where
  dynamic : Bool
  enabled : Bool

def cDataDebug (host : Host) (abi : Abi) (site : Nat) (p : Position) (w : Width)
    (o : DebugOptions) : List LoadOp :=
  let call := syncIP p ++ (cMemoryFault host abi site .debug (.memoryAddress 0)
    (BitVec.ofNat 32 w.bytes) (1#64 <<< 34#64) (ipWithSlot p)).map .check
  if o.dynamic then [.and (.masked .debug) .psr (.imm (1#64 <<< 24#64)),
    .brcondEq (.masked .debug) (.imm 0) .debug] ++ call ++ [.label .debug]
  else if o.enabled then call else []

def dataDebug (abi : Abi) (site : Nat) (p : Position) (w : Width) (o : DebugOptions) : List LoadOp :=
  let call := syncIP p ++ (expectedMemoryFault abi site .debug (.memoryAddress 0)
    (BitVec.ofNat 32 w.bytes) 0x400000000 (ipWithSlot p)).map .check
  if o.dynamic then [.and (.masked .debug) .psr (.imm 0x1000000),
    .brcondEq (.masked .debug) (.imm 0) .debug] ++ call ++ [.label .debug]
  else if o.enabled then call else []

theorem dataDebugMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (w : Width) (o : DebugOptions) :
    cDataDebug host abi site p w o = dataDebug abi site p w o := by
  simp only [cDataDebug, dataDebug, memoryFaultTyped]
  rfl

def cAlignInfo (w : Width) : BitVec 32 :=
  let size := BitVec.ofNat 32 w.bytes &&& 0xff
  size ||| (size <<< 8#32) ||| (1#32 <<< 16#32)

def alignInfo : Width → BitVec 32
  | .w1 => 0x10101
  | .w2 => 0x10202
  | .w4 => 0x10404
  | .w8 => 0x10808

def alignGuard (w : Width) (extract : Bool) : List LoadOp :=
  if w = .w1 then [] else
    [if extract then .extract (.masked .align) .address 0 (w.bytes.log2)
      else .and (.masked .align) .address (.imm (BitVec.ofNat 64 (w.bytes - 1))),
     .brcondEq (.masked .align) (.imm 0) .align]

def cAlignment (host : Host) (abi : Abi) (site : Nat) (p : Position) (w : Width)
    (extract : Bool) : List LoadOp :=
  if w.bytes ≤ 1 then []
  else alignGuard w extract ++ syncIP p ++
    (cMemoryFault host abi site .alignment (.memoryAddress 0) (cAlignInfo w)
      (1#64 <<< 34#64) (ipWithSlot p)).map .check ++ [.label .align]

def alignment (abi : Abi) (site : Nat) (p : Position) (w : Width)
    (extract : Bool) : List LoadOp :=
  match w with
  | .w1 => []
  | w => alignGuard w extract ++ syncIP p ++
    (expectedMemoryFault abi site .alignment (.memoryAddress 0) (alignInfo w)
      0x400000000 (ipWithSlot p)).map .check ++ [.label .align]

theorem alignmentMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (w : Width) (extract : Bool) :
    cAlignment host abi site p w extract = alignment abi site p w extract := by
  cases w <;> simp [cAlignment, alignment, memoryFaultTyped, Width.bytes] <;> rfl


open IA64HelperEmitters (Host)
open IA64GenericTail (Abi Operation)

structure LoadOptions where
  knownNaT : Reg → KnownNaT
  knownDirty : Reg → Bool
  knownPredicate : Option Bool
  debug : DebugOptions
  extractNaturalMask : Bool
  extractLowBit : Bool
  extractLow63 : Bool
  native : NativeOptions
  plumbing : Options

def dirty (o : LoadOptions) (r : Reg) : List LoadOp :=
  if r.val < 32 || o.knownDirty r then [] else
    let word := (r.val - 32) / 64
    let bit := (1 : Word) <<< ((r.val - 32) % 64)
    [.or (.dirty word) (.dirty word) (.imm bit)]

def clearForm (o : LoadOptions) (r : Reg) (out : Reg64) : LoadOp :=
  if r.val % 64 = 63 && o.extractLow63 then .extract out (natRef r) 0 63
  else .and out (natRef r) (.imm (~~~oneBit r))

def clearNat (o : LoadOptions) (r : Reg) (known : KnownNaT) : List LoadOp :=
  if r = 0 then [] else dirty o r ++
    if known = .clear then [] else [clearForm o r (natRef r)]

def assignNat (o : LoadOptions) (r : Reg) (known : KnownNaT) : List LoadOp :=
  if r = 0 then []
  else
    let clear := if known = .clear then natRef r else .clearedBaseNaT
    let set := if known = .set then natRef r else .setBaseNaT
    dirty o r ++
      (if known = .clear then [] else [clearForm o r clear]) ++
      (if known = .set then [] else [.or set (natRef r) (.imm (oneBit r))]) ++
      [.movcondTstNe (natRef r) .newNaT (.imm 1) set clear]

def readNat (o : LoadOptions) (r : Reg) (out : Reg64) : List LoadOp × Reg64 :=
  if r = 0 then ([], .imm 0)
  else
    let shift := r.val % 64
    let into := if shift = 0 then .mov out (natRef r) else .shr out (natRef r) shift
    let clean := if o.extractLowBit then .extract out out 0 1 else .and out out (.imm 1)
    ([into, clean], out)

def snapshots (o : LoadOptions) (l : Load) : List LoadOp :=
  [.mov .address (grRef l.base)] ++
  match l.update with
  | .register inc =>
    (readNat o l.base .baseNaT).1 ++ (readNat o inc .incrementNaT).1 ++
      [.mov .increment (grRef inc)]
  | _ => []

def afterBaseCheck (o : LoadOptions) (l : Load) (r : Reg) : KnownNaT :=
  if r ≠ 0 ∧ r = l.base ∧ o.knownPredicate = some true then .clear else o.knownNaT r

def writeback (o : LoadOptions) (l : Load) (old : KnownNaT) : List LoadOp :=
  if l.base = 0 then [] else
    match l.update with
    | .none => []
    | .immediate offset => (if offset = 0 then [.mov (.gr l.base) .address]
      else [.add (.gr l.base) .address (.imm offset)]) ++ dirty o l.base
    | .register inc =>
      let baseBit := (readNat o l.base .baseNaT).2
      let incrementBit := (readNat o inc .incrementNaT).2
      [.add .result .address .increment, .mov (.gr l.base) .result,
       .or .newNaT baseBit incrementBit] ++ assignNat o l.base old

def memOps (r : Reg) (ops : List Op) : List LoadOp :=
  ops.map (fun op => .memory r (.access (.scalar op)))

def decodeProbe (r : Reg) (ops : List ProbeOp) : List LoadOp :=
  ops.map (fun op => .memory r (.probe op))

def cEnteredLoad (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (l : Load) (o : LoadOptions) (acquireMask : BitVec 8) : List LoadOp :=
  let n := o.native
  snapshots o l ++
    if l.target = 0 then writeback o l (o.knownNaT l.base)
    else cNatCheck host abi site p l.base (o.knownNaT l.base) ++
      cDataDebug host abi (site + 1) p l.width o.debug ++
      cAlignment host abi (site + 2) p l.width o.extractNaturalMask ++
      decodeProbe l.target (cProbe host abi (site + 3) n.virtualAddress n.merced l.width n.caps) ++
      memOps l.target (qemuLd l.width o.plumbing) ++ clearNat o l.target (afterBaseCheck o l l.target) ++
      memOps l.target (explicitMB acquireMask) ++ writeback o l (afterBaseCheck o l l.base)

def enteredLoad (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : LoadOptions) : List LoadOp :=
  let n := o.native
  snapshots o l ++
    if l.target = 0 then writeback o l (o.knownNaT l.base)
    else natCheck abi site p l.base (o.knownNaT l.base) ++
      dataDebug abi (site + 1) p l.width o.debug ++ alignment abi (site + 2) p l.width o.extractNaturalMask ++
      decodeProbe l.target (expectedProbe abi (site + 3) n.virtualAddress n.merced l.width n.caps) ++
      memOps l.target (scalarPlan true l.width o.plumbing) ++ clearNat o l.target (afterBaseCheck o l l.target) ++
      (if l.acquire then memOps l.target [.mb 0 0x15] else []) ++ writeback o l (afterBaseCheck o l l.base)

theorem enteredLoadMatches (host : Host) (abi : Abi) (site : Nat) (p : Position)
    (l : Load) (o : LoadOptions) :
    cEnteredLoad host abi site p l o (if l.acquire then 0x15#8 else 0#8) = enteredLoad abi site p l o := by
  cases acq : l.acquire <;> simp [acq, cEnteredLoad, enteredLoad, natCheckMatches, dataDebugMatches,
    alignmentMatches, probePublication, (genericPublication l.width o.plumbing).1, explicitMB, memOps]


open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)

structure FrameCache where
  initialized : Option Label
  checked : Nat

def cIllegal (host : Host) (abi : Abi) (site : Nat) (p : Position) : List LoadOp :=
  [.mov .ip (.imm p.address)] ++
  (IA64GenericTail.cEmitHelper host abi site (.raiseException 2 p.address p.raw (slotArgument p))).map
    LoadOp.check

def illegal (abi : Abi) (site : Nat) (p : Position) : List LoadOp :=
  [.mov .ip (.imm p.address)] ++
  (IA64GenericTail.emitHelper abi site (.raiseException 2 p.address p.raw (slotArgument p))).map
    LoadOp.check

theorem illegalMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) :
    cIllegal host abi site p = illegal abi site p := by
  simp only [cIllegal, illegal, IA64GenericTail.helperPublication]

def cFrame (host : Host) (abi : Abi) (site : Nat) (p : Position) (r : Reg) (valid : Label)
    (committed : Bool) (cache : FrameCache) : List LoadOp × FrameCache :=
  let required := r.val - 32 + 1
  if r = 0 then (cIllegal host abi site p, cache)
  else if r.val ≥ 32 && required > cache.checked then
    let sof := cache.initialized.getD valid
    let read := if cache.initialized.isNone then [LoadOp.ldCfmSof sof] else []
    let ops := read ++ [.brcondCfmGtu sof (BitVec.ofNat 32 (r.val - 32)) valid] ++
      cIllegal host abi site p ++ [.label valid]
    (ops, if committed then ⟨some sof, required⟩ else cache)
  else ([], cache)

def frame (abi : Abi) (site : Nat) (p : Position) (r : Reg) (valid : Label)
    (committed : Bool) (cache : FrameCache) : List LoadOp × FrameCache :=
  if r = 0 then (illegal abi site p, cache)
  else if r.val < 32 || r.val + 1 - 32 ≤ cache.checked then ([], cache)
  else
    let sof := cache.initialized.getD valid
    let ops := (if cache.initialized.isSome then [] else [.ldCfmSof valid]) ++
      [.brcondCfmGtu sof (BitVec.ofNat 32 (r.val - 32)) valid] ++ illegal abi site p ++ [.label valid]
    (ops, if committed then ⟨some sof, r.val + 1 - 32⟩ else cache)

theorem frameMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (r : Reg)
    (valid : Label) (committed : Bool) (cache : FrameCache) :
    cFrame host abi site p r valid committed cache = frame abi site p r valid committed cache := by
  by_cases base : 32 ≤ r.val
  · have arithmetic : r.val - 32 + 1 = r.val - 31 := by omega
    by_cases checked : r.val - 31 ≤ cache.checked
    · have notNeeded := Nat.not_lt.mpr checked
      simp [cFrame, frame, illegalMatches, arithmetic, checked, base, notNeeded]
    · have required := Nat.lt_of_not_ge checked
      have tooHigh : ¬r.val < 32 := by omega
      cases initialized : cache.initialized <;>
        simp [cFrame, frame, initialized, illegalMatches, arithmetic, base, tooHigh, checked, required]
  · have lt : r.val < 32 := by omega
    simp [cFrame, frame, illegalMatches, base, lt]

def updated : Update → Bool
  | .none => false
  | _ => true

def hasDynamicPredicate (q : Pred) (known : Option Bool) : Bool :=
  q != 0 && known.isNone

structure IssuedLoad where
  types : List LoadOp
  continues : Bool
  deriving DecidableEq

def cIssue (host : Host) (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : LoadOptions)
    (cache : FrameCache) (acquireMask : BitVec 8) : IssuedLoad :=
  if o.knownPredicate = some false then ⟨[], true⟩
  else
    let dynamic := hasDynamicPredicate l.qp o.knownPredicate
    let commit := o.knownPredicate == some true
    let predOps := if dynamic then [LoadOp.brcondEq (.predicate l.qp) (.imm 0) .predicate] else []
    let (dest, cache) := cFrame host abi site p l.target .frameDest commit cache
    let base := if updated l.update then (cFrame host abi (site + 1) p l.base .frameBase commit cache).1 else []
    let overlap := updated l.update && l.target == l.base
    let op := if overlap then cIllegal host abi (site + 2) p
              else cEnteredLoad host abi (site + 3) p l o acquireMask
    ⟨predOps ++ dest ++ base ++ op ++ (if dynamic then [.label .predicate] else []),
      !overlap || dynamic⟩

def issue (abi : Abi) (site : Nat) (p : Position) (l : Load) (o : LoadOptions)
    (cache : FrameCache) : IssuedLoad :=
  if o.knownPredicate = some false then ⟨[], true⟩
  else
    let commit := o.knownPredicate == some true
    let (dest, cache) := frame abi site p l.target .frameDest commit cache
    let base := if updated l.update then (frame abi (site + 1) p l.base .frameBase commit cache).1 else []
    let overlap := updated l.update && l.target == l.base
    let body := if overlap then illegal abi (site + 2) p else enteredLoad abi (site + 3) p l o
    if hasDynamicPredicate l.qp o.knownPredicate then
      ⟨[.brcondEq (.predicate l.qp) (.imm 0) .predicate] ++ dest ++ base ++ body ++ [.label .predicate], true⟩
    else ⟨dest ++ base ++ body, !overlap⟩

theorem issueMatches (host : Host) (abi : Abi) (site : Nat) (p : Position) (l : Load)
    (o : LoadOptions) (cache : FrameCache) :
    cIssue host abi site p l o cache (if l.acquire then 0x15#8 else 0#8) =
      issue abi site p l o cache := by
  by_cases quiet : o.knownPredicate = some false
  · simp [cIssue, issue, quiet]
  · cases dynamic : hasDynamicPredicate l.qp o.knownPredicate <;>
      simp [cIssue, issue, quiet, dynamic, frameMatches, illegalMatches, enteredLoadMatches]

def eligibleLoad (p : Encoded.Plan) : Option Load :=
  match p.scalar with
  | .store _ => none
  | .load l => some l

def positionOf (s : Encoded.SlotInput) : Position :=
  ⟨s.address, (Encoded.raw s).zeroExtend 64, Fin.ofNat' 3 s.index.toNat⟩

def cDecodedIssue (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (o : LoadOptions) (cache : FrameCache) : Option IssuedLoad := do
  let p ← Encoded.sourcePlan s
  let l ← eligibleLoad p
  let opts := {o with plumbing := {o.plumbing with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}}
  some (cIssue host abi site (positionOf s) l opts cache p.explicitAfter)

def decodedIssue (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (o : LoadOptions) (cache : FrameCache) : Option IssuedLoad := do
  let p ← Encoded.guestPlan s
  let l ← eligibleLoad p
  let opts := {o with plumbing := {o.plumbing with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}}
  some (issue abi site (positionOf s) l opts cache)

theorem decodedIssueMatches (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (o : LoadOptions) (cache : FrameCache) :
    cDecodedIssue host abi site s o cache = decodedIssue abi site s o cache := by
  unfold cDecodedIssue decodedIssue
  rw [Encoded.rawPlanMatches]
  cases selected : Encoded.guestPlan s with
  | none => rfl
  | some p =>
    have picked : Encoded.tags.findSome? (Encoded.architecturalCandidate s) = some p :=
      (Option.filter_eq_some.mp selected).1
    obtain ⟨tag, _, recognized⟩ := List.exists_of_findSome?_eq_some picked
    unfold Encoded.architecturalCandidate at recognized
    split at recognized
    · injection recognized with eq
      subst p
      cases tag <;> simp [eligibleLoad, Encoded.architecturalPlan, Encoded.isStore, issueMatches]
      all_goals exact issueMatches _ _ _ _ _ _ _
    · contradiction


open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64FenceEmission (SlotPublication sourceSlotPublication referenceSlotPublication)
open IA64Add (Context realSlot)

inductive PublishedLoadOp where
  | control (op : IA64FenceEmission.Stream.IR)
  | operation (op : LoadOp)
  deriving DecidableEq

def slotRI (index : BitVec 2) : IA64Slot.Slot := realSlot (Fin.ofNat' 3 index.toNat)

def lookupContext (s : Encoded.SlotInput) (ctx : Context) (ri : Option (BitVec 8))
    (fromC : Bool) : Context :=
  let template := FullDecodeSpec.templateBits s.low
  let stop := if fromC then FullDecodeImplementation.cStop template s.index
                       else IA64Add.templateAddStop template s.index
  {ctx with knownRI := ri.map (fun r : BitVec 8 => r.zeroExtend 64), stopAfter := stop}

def loadControls (s : Encoded.SlotInput) (c : Context) (z o : Word) (opts : LoadOptions) : LoadOptions :=
  let known := IA64FenceEmission.cachedPredicate z o ((Encoded.raw s).extractLsb' 0 6)
  {opts with knownPredicate := known, debug := ⟨c.debugDynamic, c.debugFlag⟩}

def cLoadSlot (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : IA64FenceEmission.TbContext) (pcNext : Word) :
    Option (List PublishedLoadOp) := do
  let c := lookupContext s ctx ri true
  let issued ← cDecodedIssue host abi (site + 5) s (loadControls s c z o opts) cache
  let slot := slotRI s.index
  let p := sourceSlotPublication host abi site state ⟨s.address, slot.number⟩ slot c [] tb.options
  let terminal := IA64FenceEmission.sourceTerminal host abi (site + 4) c.trackSuppression tb
  let post := IA64FenceEmission.Stream.sourcePost p s.address slot c terminal pcNext
  return (IA64FenceEmission.Stream.sourcePrefix p slot c).map .control ++
    issued.types.map .operation ++ (if issued.continues then post.map .control else [])

def loadSlot (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : IA64FenceEmission.TbContext) (pcNext : Word) :
    Option (List PublishedLoadOp) := do
  let c := lookupContext s ctx ri false
  let issued ← decodedIssue abi (site + 5) s (loadControls s c z o opts) cache
  let slot := slotRI s.index
  let p := referenceSlotPublication abi site state s.address slot c [] tb.options
  let terminal := IA64FenceEmission.referenceTerminal abi (site + 4) c.trackSuppression tb
  let post := IA64FenceEmission.Stream.referencePost p s.address slot c terminal pcNext
  return (IA64FenceEmission.Stream.referencePrefix p slot c).map .control ++
    issued.types.map .operation ++ (if issued.continues then post.map .control else [])

theorem loadSlotMatches (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (state : IA64Slot.State) (ctx : Context) (ri : Option (BitVec 8)) (z o : Word)
    (opts : LoadOptions) (cache : FrameCache) (tb : IA64FenceEmission.TbContext) (pcNext : Word)
    (valid : FullDecodeSpec.validTemplate (FullDecodeSpec.templateBits s.low) = true)
    (_abi : abi.pointer64 = true)
    (_entrySize : 0 < opts.native.caps.entryBytes ∧ opts.native.caps.entryBytes < 2 ^ 64) :
    cLoadSlot host abi site s state ctx ri z o opts cache tb pcNext =
      loadSlot abi site s state ctx ri z o opts cache tb pcNext := by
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
  simp only [cLoadSlot, loadSlot, context, decodedIssueMatches]
  simp only [IA64SystemM24.publicationFor, IA64FenceEmission.terminalPublication]
  cases emitted : decodedIssue abi (site + 5) s
      (loadControls s (lookupContext s ctx ri false) z o opts) cache with
  | none => rfl
  | some issued =>
    simp only [IA64FenceEmission.Stream.postMatches]
    rw [IA64FenceEmission.Stream.prefixMatches _ _ _ rt]

end TcgMemory.ScalarPublication

/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.Encoded

open FullDecodeSpec FullDecodeImplementation

inductive LoadOpcode where
  | ld1 | ld2 | ld4 | ld8

def loadTag : LoadOpcode → Tag
  | .ld1 => .ld1
  | .ld2 => .ld2
  | .ld4 => .ld4
  | .ld8 => .ld8

def legalLoad (k : LoadOpcode) (s : SlotInput) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (cForm (loadTag k))
    s.low s.high s.index

private theorem modeUnique (k : LoadOpcode) (tag : Tag) (raw : Slot)
    (load : matchesMode (loadTag k) raw) (other : matchesMode tag raw) :
    tag = loadTag k := by
  cases k <;> cases tag <;> first | rfl |
    simp only [matchesMode, loadTag, isStore, isRelease, sizeCode, width, if_false, if_true] at load other
    bv_decide

private theorem onlySelected {α β : Type} (items : List α)
    (choose : α → Option β) (wanted : α) (value : β) (present : wanted ∈ items)
    (hit : choose wanted = some value)
    (unique : ∀ current, current ≠ wanted → choose current = none) :
    items.findSome? choose = some value := by
  classical
  induction items with
  | nil => simp at present
  | cons first rest ih =>
    by_cases equal : first = wanted
    · subst first
      simp [List.findSome?_cons, hit]
    · have restHas : wanted ∈ rest := by
        have cases := List.mem_cons.mp present
        exact cases.resolve_left (fun h => equal h.symm)
      simp [List.findSome?_cons, unique first equal, ih restHas]

theorem allocatedLoadPlan (k : LoadOpcode) (s : SlotInput) (legal : legalLoad k s) :
    guestPlan s = some (architecturalPlan s (loadTag k)) := by
  obtain ⟨valid, index, unit, opcode⟩ := legal
  have scope : inScope (raw s) := by
    cases k <;> exact opcode.1
  have slot : validMemorySlot s := by
    refine ⟨valid, index, ?_⟩
    cases k <;> exact unit
  have mode : matchesMode (loadTag k) (raw s) := by
    cases k <;> simpa [aEncoding, cForm, loadTag, hasExtension, matchesMode,
      isStore, sizeCode, width] using opcode.2
  have matchTag : architecturalCandidate s (loadTag k) = some (architecturalPlan s (loadTag k)) := by
    simp [architecturalCandidate, scope, slot, mode]
  have noneOthers (tag : Tag) (distinct : tag ≠ loadTag k) : architecturalCandidate s tag = none := by
    have notMode : ¬ matchesMode tag (raw s) := fun h => distinct (modeUnique k tag (raw s) mode h)
    simp [architecturalCandidate, notMode]
  have member : loadTag k ∈ tags := by cases k <;> simp [tags, loadTag]
  unfold guestPlan
  rw [onlySelected tags _ _ _ member matchTag noneOthers]
  cases k <;> rfl

end TcgMemory.Encoded

namespace TcgMemory.ScalarPublication

open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)
open IA64Add (Context)

theorem wholeLoad (k : Encoded.LoadOpcode) (host : Host) (abi : Abi) (site : Nat)
    (s : Encoded.SlotInput) (state : IA64Slot.State) (ctx : Context) (ri : Option (BitVec 8))
    (z o : Word) (opts : LoadOptions) (cache : FrameCache) (tb : IA64FenceEmission.TbContext)
    (pcNext : Word) (legal : Encoded.legalLoad k s) (abi64 : abi.pointer64 = true)
    (entrySize : 0 < opts.native.caps.entryBytes ∧ opts.native.caps.entryBytes < 2 ^ 64) :
    cLoadSlot host abi site s state ctx ri z o opts cache tb pcNext =
      loadSlot abi site s state ctx ri z o opts cache tb pcNext ∧
    (loadSlot abi site s state ctx ri z o opts cache tb pcNext).isSome = true := by
  refine ⟨loadSlotMatches host abi site s state ctx ri z o opts cache tb pcNext legal.1 abi64 entrySize, ?_⟩
  have active := Encoded.allocatedLoadPlan k s legal
  cases k <;>
    simp [loadSlot, decodedIssue, active, Encoded.loadTag, Encoded.architecturalPlan,
      Encoded.isStore, eligibleLoad]

abbrev ld1Publication := wholeLoad .ld1
abbrev ld2Publication := wholeLoad .ld2
abbrev ld4Publication := wholeLoad .ld4
abbrev ld8Publication := wholeLoad .ld8

end TcgMemory.ScalarPublication
