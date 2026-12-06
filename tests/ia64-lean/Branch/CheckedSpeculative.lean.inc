/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.CheckSpecPublication

open IA64Branch.ChainEmission
open FullDecodeSpec (Observation aBundleEncoding aBundle templateBits)
open FullDecodeImplementation
open IA64HelperEmitters (Host)
open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

inductive FlagState where
  | unknown | knownClear | knownSet
  deriving DecidableEq

structure Options where
  slot : SelectedInputs
  enabledBanks : BitVec 2
  rotationSynced : Bool
  floatNaT : FlagState
  extractNatBit : Bool

structure Fields where
  reg : Fin 128
  float : Bool

inductive Step where
  | common (op : Op)
  | andDisabledI64 (mask : Word)
  | brcondEnabledI64 (literal : Word)
  | shrDisabledIsrI64 (amount : Nat)
  | storeDisabledIsrI64
  | enabledLabel
  | ldCurrentRotation8uI32
  | ldMaterializedRotation8uI32
  | brcondEqualRotationI32
  | rotationLabel
  | movNatBitsI64 (float : Bool) (bank : Nat)
  | shrNatBitsI64 (float : Bool) (bank shift : Nat)
  | andNatBitI64 (mask : Word)
  | extractNatBitI64 (offset width : Nat)
  | brcondKnownNatI64 (value literal : Word)
  | brcondNatI64 (literal : Word)
  | noRecovery
  deriving DecidableEq

structure Emission where
  stops : Bool
  allocated : Nat
  ir : List Step
  deriving DecidableEq

def fields (wire : Observation) : Fields :=
  let r := wire.extractLsb' 202 7
  ⟨⟨r.toNat, r.isLt⟩, wire.getLsbD 10⟩

def banks (f : Fields) : BitVec 2 :=
  if f.float && f.reg.val ≥ 32 then 2 else if f.float && f.reg.val ≥ 2 then 1 else 0

def guards (raise rotate : List Operation) (x : Options) (f : Fields) : List Step :=
  let use := banks f
  let unchecked := use &&& ~~~x.enabledBanks
  let mask := (if unchecked.getLsbD 0 then 0x40000 else 0) |||
    (if unchecked.getLsbD 1 then 0x80000 else 0)
  let dis := if unchecked = 0 then [] else
    [.andDisabledI64 mask, .brcondEnabledI64 0, .shrDisabledIsrI64 18, .storeDisabledIsrI64,
      .common (.movI64 .ip (.literal x.slot.prepare.complete.sourceIp))] ++
    raise.map (fun op => Step.common (.generic op)) ++ [.enabledLabel]
  let sync := if use.getLsbD 1 && !x.rotationSynced then
    [.ldCurrentRotation8uI32, .ldMaterializedRotation8uI32, .brcondEqualRotationI32] ++
      rotate.map (fun op => Step.common (.generic op)) ++ [.rotationLabel]
    else []
  dis ++ sync

def lowerNatBit (extract : Bool) : Step := if extract then .extractNatBitI64 0 1 else .andNatBitI64 1

def cReadNatBit (extract : Bool) : Step :=
  let mask : Word := 1
  if (mask &&& (mask + 1) == 0) && extract then .extractNatBitI64 0 1 else .andNatBitI64 mask

theorem readNatBitMatches (extract : Bool) : cReadNatBit extract = lowerNatBit extract := by
  cases extract <;> rfl

def readNaT (extract : Step) (f : Fields) (x : Options) : List Step :=
  let const := if f.float then
    if f.reg.val ≤ 1 then some 0
    else match x.floatNaT with | .unknown => none | .knownClear => some 0 | .knownSet => some 1
    else if f.reg = 0 then some 0 else none
  match const with
  | some value => [.brcondKnownNatI64 value 0]
  | none =>
    let bank := f.reg.val / 64
    let shift := f.reg.val % 64
    [if shift = 0 then .movNatBitsI64 f.float bank else .shrNatBitsI64 f.float bank shift,
     extract, .brcondNatI64 0]

def rotationArgs : List Operand := [⟨.ptr, .env⟩]

def rotationInfo : IA64HelperEmitters.Metadata :=
  IA64HelperEmitters.expectedMetadata ⟨"sync_rotating_fr", .noResult, [.env], 0⟩

theorem rotationMatches (host : Host) :
    (IA64HelperEmitters.compiled_sync_rotating_fr host).metadata = rotationInfo := by cases host <;> decide

def core (beforeNat : List Step) (complete : CompleteInputs → CompleteResult) (success : List Op)
    (stop : List Op) (f : Fields) (x : Options) (extract : Step) : Emission :=
  let entered := enter x.slot.prepare
  let c := entered.complete
  let knownZero := x.slot.prepare.knownZero.getLsbD x.slot.prepare.qp.val
  let knownOne := x.slot.prepare.knownOne.getLsbD x.slot.prepare.qp.val
  let skip := x.slot.prepare.qp.val != 0 && !knownOne
  let taken := complete {c with hasSkip := skip}
  let gate := if skip then [Step.common (.brcondI64 false (.pr x.slot.prepare.qp) 0 6)] else []
  let tail := if skip then [Step.common (.setLabel 6)] else []
  let code := if knownZero then []
    else gate ++ beforeNat ++ readNaT extract f x ++ taken.exit.code.map .common ++ [.noRecovery] ++ tail
  ⟨c.trackSuppression, if knownZero then c.chaining.allocated.val else taken.exit.allocated,
    code ++ (success ++ stop).map .common⟩

def cEmit (host : Host) (abi : Abi) (site : Nat) (f : Fields) (x : Options) : Emission :=
  let c := x.slot.prepare.complete
  let raise := cEmitHelper host abi (16 * site + 9)
    (.raiseException 31 c.sourceIp 0 (x.slot.prepare.slot.zeroExtend 32))
  let rotate := cAppendCall abi (16 * site + 10) [] rotationArgs
    (IA64HelperEmitters.compiled_sync_rotating_fr host).metadata
  let result := core (guards raise rotate x f) (cCompleteDirect host abi site)
    (cSuccess host abi (16 * site + 3) c) (cFallthrough host abi site x.slot)
    f x (cReadNatBit x.extractNatBit)
  {result with ir := (cPrefix host abi site x.slot).map .common ++ result.ir}

def emit (abi : Abi) (site : Nat) (f : Fields) (x : Options) : Emission :=
  let c := x.slot.prepare.complete
  let raise := emitHelper abi (16 * site + 9)
    (.raiseException 31 c.sourceIp 0 (x.slot.prepare.slot.zeroExtend 32))
  let rotate := appendCall abi (16 * site + 10) [] rotationArgs rotationInfo
  let result := core (guards raise rotate x f) (completeDirect abi site)
    (success abi (16 * site + 3) c) (fallthrough abi site x.slot) f x (lowerNatBit x.extractNatBit)
  {result with ir := (prefixIR abi site x.slot).map .common ++ result.ir}

theorem emitMatches (host : Host) (abi : Abi) (site : Nat) (f : Fields) (x : Options) :
    cEmit host abi site f x = emit abi site f x := by
  have completed := funext (directGeneratorPublication host abi site)
  simp only [cEmit, emit, helperPublication, IA64GenericTail.callPublication, rotationMatches, completed,
    successPublication, fallthroughPublication, prefixPublication, readNatBitMatches]

def legal (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.iMisc .check) low high index

def cChkSlot (host : Host) (abi : Abi) (site : Nat) (x : Options)
    (low high ip : Word) (index : BitVec 2) : Option Emission :=
  let wire := bundleCHK_S low high ip index
  if wire.getLsbD 394 then
    let pc := prepareObservation x.slot.prepare wire index .short
    let slot := {x.slot with prepare := pc, stop := cStop ((cTemplate low).setWidth 5) index}
    some (cEmit host abi site (fields wire) {x with slot := slot})
  else none

def chkSlot (abi : Abi) (site : Nat) (x : Options) (low high ip : Word) (index : BitVec 2) : Emission :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.iMisc .check) low high ip index
  let pc := prepareObservation x.slot.prepare wire index .short
  let slot := {x.slot with prepare := pc, stop := IA64Branch.B1.sdmStop (templateBits low) index}
  emit abi site (fields wire) {x with slot := slot}

theorem publication (host : Host) (abi : Abi) (site : Nat) (x : Options)
    (low high ip : Word) (index : BitVec 2) (assigned : legal low high index) :
    cChkSlot host abi site x low high ip index = some (chkSlot abi site x low high ip index) := by
  obtain ⟨decoded, selected⟩ := CHK_S_complete low high ip index
  unfold cChkSlot
  rw [if_pos (selected.mpr assigned)]
  simp only [chkSlot, shortStop low index assigned.1, decoded, emitMatches]

end IA64Branch.CheckSpecPublication
