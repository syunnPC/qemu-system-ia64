/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

structure SelectedInputs where
  prepare : PrepareInputs
  dbDynamic : Bool
  dbFlag : Bool
  nextVaImplemented : Bool
  nextPaImplemented : Bool
  stop : Bool

def cSetRi (old : Option (BitVec 8)) (slot : BitVec 8) : List Op :=
  let value := slot.zeroExtend 64
  match old with
  | some previous => xorIR .psr .psr ((previous ^^^ slot).zeroExtend 64 <<< @RI_SHIFT@#64)
  | none => andIR .psr .psr (~~~(3#64 <<< @RI_SHIFT@#64)) ++ orIR .psr .psr (value <<< @RI_SHIFT@#64)

def setRi (old : Option (BitVec 8)) (slot : BitVec 8) : List Op :=
  let place := fun v : BitVec 8 => v.zeroExtend 64 <<< 41#64
  match old with
  | some previous => xorIR .psr .psr (place (previous ^^^ slot))
  | none => [.andI64 .psr .psr (.literal (~~~(3#64 <<< 41#64)))] ++ orIR .psr .psr (place slot)

theorem setRiPublication (old : Option (BitVec 8)) (slot : BitVec 8) :
    cSetRi old slot = setRi old slot := by
  have mask : plainAndMask (~~~(3#64 <<< 41#64)) := by unfold plainAndMask; decide
  cases old with
  | none => simp only [cSetRi, setRi, andIR_plain _ _ _ mask]
  | some previous => rfl

def cDebug (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : List Op :=
  let ip := x.prepare.complete.sourceIp
  let helper := (cEmitHelper host abi (16 * site + 5) (.debug ip (x.prepare.slot.zeroExtend 32))).map
    GenericIR.generic
  if x.dbDynamic then
    andIR (.guard 7) .psr (1#64 <<< @DB_SHIFT@#64) ++
      [.brcondI64 false (.guard 7) 0 7] ++ helper ++ [.setLabel 7]
  else if x.dbFlag then helper else []

def debug (abi : Abi) (site : Nat) (x : SelectedInputs) : List Op :=
  let ip := x.prepare.complete.sourceIp
  let helper := (emitHelper abi (16 * site + 5) (.debug ip (x.prepare.slot.zeroExtend 32))).map GenericIR.generic
  if x.dbDynamic then
    [.andI64 (.guard 7) .psr (.literal (1#64 <<< 24#64)), .brcondI64 false (.guard 7) 0 7] ++
      helper ++ [.setLabel 7]
  else if x.dbFlag then helper else []

theorem debugPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : cDebug host abi site x = debug abi site x := by
  have mask : plainAndMask (1#64 <<< 24#64) := by unfold plainAndMask; decide
  simp only [cDebug, debug, andIR_plain _ _ _ mask, helperPublication, List.append_assoc]
  rfl

def cSnapshot (site : Nat) (enabled : Bool) : List Op :=
  if enabled then
    andIR (.suppression site) .psr @SUPPRESS_MASK@#64 ++
      [.stI64 (.suppression site) .savedSuppression]
  else []

def snapshot (site : Nat) (enabled : Bool) : List Op :=
  if enabled then
    [.andI64 (.suppression site) .psr (.literal 0x28e000000000#64),
     .stI64 (.suppression site) .savedSuppression]
  else []

theorem snapshotPublication (site : Nat) (enabled : Bool) :
    cSnapshot site enabled = snapshot site enabled := by
  have mask : plainAndMask 0x28e000000000#64 := by unfold plainAndMask; decide
  simp [cSnapshot, snapshot, andIR_plain _ _ _ mask]

-- For the three branch forms the slot loop updates tracked RI before
-- entering the opcode, and the instruction cannot change PSR/trap state.
def enter (x : PrepareInputs) : PrepareInputs :=
  let c := x.complete
  let chaining := {c.chaining with natSafe := true}
  let complete := {c with savedPsr := false, knownRi := some x.slot, chaining := chaining}
  {x with complete := complete}

def cFallthrough (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : List Op :=
  let c := x.prepare.complete
  let last := c.completionSlot == 2
  let ip := if last then c.sourceIp + @BUNDLE_SIZE@#64 else c.sourceIp
  let slot := if last then 0 else x.prepare.slot + 1
  let slots := (slot.zeroExtend 32 &&& 3#32) ||| ((c.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32)
  let trap := if c.nativeDynamic || c.singleStep ||
        !(if c.virtual then x.nextVaImplemented else x.nextPaImplemented) then
    (cEmitNativeRefs host abi (16 * site + 6) (.i64 ip) .cpuPsr c.sourceIp slots 0 0).map GenericIR.generic
    else []
  let advance := cSetRi (some x.prepare.slot) slot ++ (if last then moveIR .ip (.literal ip) else [])
  let leave := if c.trackSuppression then
    [.st8I32 (if x.stop then 1 else 0) .groupStart, .stI32 (slot.zeroExtend 32) .faultSlot] ++
      (cExit host abi (16 * site + 7) c.chaining.exitOptions).map GenericIR.generic
    else []
  trap ++ advance ++ leave

def fallthrough (abi : Abi) (site : Nat) (x : SelectedInputs) : List Op :=
  let c := x.prepare.complete
  let last := c.completionSlot == 2
  let ip := if last then c.sourceIp + 16 else c.sourceIp
  let slot := if last then 0 else x.prepare.slot + 1
  let slots := (slot.zeroExtend 32 &&& 3#32) ||| ((c.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32)
  let trap := if c.nativeDynamic || c.singleStep ||
        !(if c.virtual then x.nextVaImplemented else x.nextPaImplemented) then
    (emitNativeRefs abi (16 * site + 6) (.i64 ip) .cpuPsr c.sourceIp slots 0 0).map GenericIR.generic
    else []
  let advance := setRi (some x.prepare.slot) slot ++
    (if last then [.movI64 .ip (.literal ip)] else [])
  let leave := if c.trackSuppression then
    [.st8I32 (if x.stop then 1 else 0) .groupStart, .stI32 (slot.zeroExtend 32) .faultSlot] ++
      (exit abi (16 * site + 7) c.chaining.exitOptions).map GenericIR.generic
    else []
  trap ++ advance ++ leave

theorem fallthroughPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : cFallthrough host abi site x = fallthrough abi site x := by
  simp [cFallthrough, fallthrough, nativeRefsPublication, exitPublication, moveIR, setRiPublication]

def cPrefix (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : List Op :=
  let c := x.prepare.complete
  cSetRi c.knownRi x.prepare.slot ++ cDebug host abi site x ++
    cSnapshot (16 * site + 8) c.trackSuppression

def prefixIR (abi : Abi) (site : Nat) (x : SelectedInputs) : List Op :=
  let c := x.prepare.complete
  setRi c.knownRi x.prepare.slot ++ debug abi site x ++ snapshot (16 * site + 8) c.trackSuppression

theorem prefixPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : cPrefix host abi site x = prefixIR abi site x := by
  simp only [cPrefix, prefixIR, setRiPublication, debugPublication, snapshotPublication]

def cEnvelope (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) (result : CompleteResult) : CompleteResult :=
  let c := x.prepare.complete
  let code := cPrefix host abi site x ++ result.exit.code ++
    (if result.noReturn then [] else cFallthrough host abi site x)
  ⟨result.noReturn || c.trackSuppression, {result.exit with code := code}⟩

def envelope (abi : Abi) (site : Nat) (x : SelectedInputs) (result : CompleteResult) : CompleteResult :=
  let c := x.prepare.complete
  let code := prefixIR abi site x ++ result.exit.code ++ (if result.noReturn then [] else fallthrough abi site x)
  ⟨result.noReturn || c.trackSuppression, {result.exit with code := code}⟩

theorem envelopePublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) (result : CompleteResult) :
    cEnvelope host abi site x result = envelope abi site x result := by
  simp only [cEnvelope, envelope, prefixPublication, fallthroughPublication]

def cSelected (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : CompleteResult :=
  cEnvelope host abi site x (cCore host abi site (enter x.prepare))

def selected (abi : Abi) (site : Nat) (x : SelectedInputs) : CompleteResult :=
  envelope abi site x (core abi site (enter x.prepare))

theorem selectedPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : cSelected host abi site x = selected abi site x := by
  simp [cSelected, selected, corePublication, envelopePublication]

end IA64Branch.ChainEmission
