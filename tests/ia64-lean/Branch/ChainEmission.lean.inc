/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail
abbrev Word := BitVec 64

structure Inputs where
  allocated : Fin 256
  natSafe : Bool
  knownClear : Bool
  keyClear : Bool
  noGotoTb : Bool
  firstAddress : Word
  destination : Word
  exitOptions : ExitOptions
  tbRW : Word
  splitWxDiff : Word

open IA64GenericBookkeeping hiding Word

-- Site 0 denotes the fresh NaT-merge temporary and its associated lookup label.
abbrev Op := GenericIR Nat

def natGuard (nonzero : Bool) : List Op :=
  [.orI64 (.guard 0) (.nat 0) (.nat 1), .brcondI64 nonzero (.guard 0) 0 0]

structure Result where
  allocated : Nat
  code : List Op
  deriving DecidableEq

def samePage (first destination : Word) : Bool :=
  ((destination ^^^ first) &&& ~~~((1#64 <<< @PAGE_BITS@#64) - 1)) == 0

def cChain (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : Inputs) : Result :=
  let fallback := (cExit host abi site x.exitOptions).map GenericIR.generic
  if h : x.allocated.val < 2 then
    if x.natSafe && !x.exitOptions.irqDeferred &&
        (if x.noGotoTb then false else samePage x.firstAddress x.destination) then
      let lookup := !x.knownClear
      ⟨x.allocated.val + 1,
        (if lookup then natGuard x.keyClear else []) ++
        (cDirect abi x.exitOptions x.tbRW x.splitWxDiff ⟨x.allocated.val, h⟩).map GenericIR.generic ++
        (if lookup then .setLabel 0 :: fallback else [])⟩
    else ⟨x.allocated.val, fallback⟩
  else ⟨x.allocated.val, fallback⟩

def chain (abi : Abi) (site : Nat) (x : Inputs) : Result :=
  let fallback := (exit abi site x.exitOptions).map GenericIR.generic
  if h : x.allocated.val < 2 then
    if x.natSafe && !x.exitOptions.irqDeferred && !x.noGotoTb &&
        samePage x.firstAddress x.destination then
      let directOps := (direct abi x.exitOptions x.tbRW x.splitWxDiff
        ⟨x.allocated.val, h⟩).map GenericIR.generic
      ⟨x.allocated.val + 1, if x.knownClear then directOps else
        natGuard x.keyClear ++ directOps ++
          (.setLabel 0 :: fallback)⟩
    else ⟨x.allocated.val, fallback⟩
  else ⟨x.allocated.val, fallback⟩

theorem chainPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : Inputs) : cChain host abi site x = chain abi site x := by
  by_cases slot : x.allocated.val < 2 <;> cases disable : x.noGotoTb <;>
    cases clear : x.knownClear <;>
    simp [cChain, chain, slot, disable, clear, exitPublication, directPublication,
      Bool.and_assoc]

structure ExtractOptions where
  directRi : Bool
  low43 : Bool
  andImm3 : Bool
  low2 : Bool

def extractRi (o : ExtractOptions) (shift : Nat) : List Op :=
  let ri : TcgValue Nat := .guard 1
  if o.directRi then [.extractI64 ri .psr shift 2]
  else if o.low43 then [.extractI64 ri .psr 0 (shift + 2), .shrI64 ri ri shift]
  else if o.andImm3 then
    [.shrI64 ri .psr shift] ++
      (if o.low2 then [.extractI64 ri ri 0 2] else andIR ri ri 3)
  else [.shlI64 ri .psr (64 - 2 - shift), .shrI64 ri ri 62]

def cExitPrefix (o : ExtractOptions) (groupStart : Bool) (knownRi : Option (BitVec 8)) (dest : Word) : List Op :=
  [.st8I32 (if groupStart then 1 else 0) .groupStart] ++
    (match knownRi with
    | some ri => [.stI32 (ri.zeroExtend 32) .faultSlot]
    | none => extractRi o @RI_SHIFT@ ++ [.extrlI64I32 2 (.guard 1),
        .stTempI32 2 .faultSlot]) ++
    andIR .psr .psr (~~~(3#64 <<< @RI_SHIFT@#64)) ++ moveIR .ip (.literal dest)

def exitPrefix (o : ExtractOptions) (groupStart : Bool) (knownRi : Option (BitVec 8)) (dest : Word) : List Op :=
  [.st8I32 (if groupStart then 1 else 0) .groupStart] ++
    (match knownRi with
    | some ri => [.stI32 (ri.zeroExtend 32) .faultSlot]
    | none => extractRi o 41 ++ [.extrlI64I32 2 (.guard 1),
        .stTempI32 2 .faultSlot]) ++
    [.andI64 .psr .psr (.literal (~~~(3#64 <<< 41#64))), .movI64 .ip (.literal dest)]

def cGotoGroup (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (x : Inputs)
    (o : ExtractOptions) (groupStart : Bool) (knownRi : Option (BitVec 8)) : Result :=
  let result := cChain host abi site x
  { result with code := cExitPrefix o groupStart knownRi x.destination ++ result.code }

theorem gotoGroupPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : Inputs) (o : ExtractOptions) (groupStart : Bool) (knownRi : Option (BitVec 8)) :
    cGotoGroup host abi site x o groupStart knownRi =
      let result := chain abi site x
      { result with code := exitPrefix o groupStart knownRi x.destination ++ result.code } := by
  have plain : plainAndMask (~~~(3#64 <<< 41#64)) := by unfold plainAndMask; decide
  rw [cGotoGroup, chainPublication]
  unfold cExitPrefix exitPrefix
  rw [andIR_plain _ _ _ plain]
  simp [moveIR]

end IA64Branch.ChainEmission
