/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

structure SelfLoop where
  label : Option Nat
  bundleIp : Word

structure CloopFill where
  valid : Bool
  release : Bool
  parallel : Bool
  userOnly : Bool
  storeSlot : BitVec 8
  base : Fin 128
  source : Fin 128
  dirtyKnown : Bool
  mmuIndex : BitVec 32

structure CompleteInputs where
  sourceIp : Word
  displacement : Word
  completionSlot : BitVec 8
  hasSkip : Bool
  recordIipa : Bool
  knownIC : Option Bool
  trackSuppression : Bool
  nativeDynamic : Bool
  singleStep : Bool
  takenTrap : Bool
  virtual : Bool
  vaImplemented : Bool
  paImplemented : Bool
  savedPsr : Bool
  knownRi : Option (BitVec 8)
  extract : ExtractOptions
  chaining : Inputs
  callNatKnownClear0 : Word
  callNatKnownClear1 : Word
  cplKnown : Bool
  exitAfterBundle : Bool
  selfLoop : SelfLoop
  fill : CloopFill

structure CompleteResult where
  noReturn : Bool
  exit : Result
  deriving DecidableEq

def cSuccess (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) : List Op :=
  let historyLabel := 3 + 16 * site
  let suppressionLabel := 4 + 16 * site
  let history := [.stI64 (.literal (x.sourceIp &&& ~~~(@BUNDLE_SIZE@#64 - 1))) .iipa]
  let completed := if x.recordIipa && x.knownIC.getD true then
    if x.knownIC.isSome then history else
      andIR (.guard historyLabel) .psr (1#64 <<< @IC_SHIFT@#64) ++
        [.brcondI64 false (.guard historyLabel) 0 historyLabel] ++ history ++ [.setLabel historyLabel]
    else []
  let suppression := if x.trackSuppression then
    [.ldI64 (.suppression site) .savedSuppression,
     .brcondI64 false (.suppression site) 0 suppressionLabel] ++
      (cEmitHelper host abi site .clearSuppression).map GenericIR.generic ++ [.setLabel suppressionLabel]
    else []
  completed ++ suppression

def success (abi : Abi) (site : Nat) (x : CompleteInputs) : List Op :=
  let historyLabel := 3 + 16 * site
  let suppressionLabel := 4 + 16 * site
  let history := [.stI64 (.literal (x.sourceIp &&& 0xfffffffffffffff0#64)) .iipa]
  let completed := match x.recordIipa, x.knownIC with
    | true, some true => history
    | true, none =>
        [.andI64 (.guard historyLabel) .psr (.literal 8192), .brcondI64 false (.guard historyLabel) 0 historyLabel] ++
          history ++ [.setLabel historyLabel]
    | _, _ => []
  let suppression := if x.trackSuppression then
    [.ldI64 (.suppression site) .savedSuppression,
     .brcondI64 false (.suppression site) 0 suppressionLabel] ++
      (emitHelper abi site .clearSuppression).map GenericIR.generic ++ [.setLabel suppressionLabel]
    else []
  completed ++ suppression

theorem successPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) : cSuccess host abi site x = success abi site x := by
  have plain : plainAndMask (1#64 <<< 13#64) := by unfold plainAndMask; decide
  unfold cSuccess success
  simp only [helperPublication, andIR_plain _ _ _ plain]
  cases record : x.recordIipa <;> cases fact : x.knownIC with
  | none => simp [record, fact]
  | some ic => cases ic <;> simp [record, fact]

def cCompleteDirect (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) : CompleteResult :=
  let target := x.sourceIp + x.displacement
  let native := if x.nativeDynamic || x.singleStep || x.takenTrap ||
        !(if x.virtual then x.vaImplemented else x.paImplemented) then
    (if x.savedPsr then [.ldI64 (.savedTrapPsr site) .savedPsr] else []) ++
      (cEmitNativeRefs host abi (16 * site + 1) (.i64 target)
        (if x.savedPsr then .savedTrapPsr site else .cpuPsr)
        x.sourceIp ((x.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32)
        (1#32 <<< @TAKEN_SHIFT@#32) 0).map GenericIR.generic
    else []
  let exit := cGotoGroup host abi (16 * site + 2) {x.chaining with destination := target} x.extract true x.knownRi
  ⟨!x.hasSkip, { exit with code := cSuccess host abi (16 * site) x ++ native ++ exit.code }⟩

def completeDirect (abi : Abi) (site : Nat) (x : CompleteInputs) : CompleteResult :=
  let target := x.sourceIp + x.displacement
  let native := if x.nativeDynamic || x.singleStep || x.takenTrap ||
        !(if x.virtual then x.vaImplemented else x.paImplemented) then
    (if x.savedPsr then [.ldI64 (.savedTrapPsr site) .savedPsr] else []) ++
      (emitNativeRefs abi (16 * site + 1) (.i64 target)
        (if x.savedPsr then .savedTrapPsr site else .cpuPsr)
        x.sourceIp ((x.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32) 1 0).map GenericIR.generic
    else []
  let exit := chain abi (16 * site + 2) {x.chaining with destination := target}
  let code := success abi (16 * site) x ++ native ++
    exitPrefix x.extract true x.knownRi target ++ exit.code
  ⟨!x.hasSkip, { exit with code := code }⟩

theorem directGeneratorPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) : cCompleteDirect host abi site x = completeDirect abi site x := by
  simp only [cCompleteDirect, completeDirect, gotoGroupPublication, successPublication,
    nativeRefsPublication, List.append_assoc]
  rfl

end IA64Branch.ChainEmission
