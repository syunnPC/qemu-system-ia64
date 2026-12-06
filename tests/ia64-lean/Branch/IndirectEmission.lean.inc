/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

def cIndirect (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) (reg : Fin 8) : CompleteResult :=
  let target : TcgValue Nat := .branchTarget site
  let setup := andIR target (.br reg) (~~~(@BUNDLE_SIZE@#64 - 1))
  let psrRead := if x.savedPsr then [.ldI64 (.savedTrapPsr site) .savedPsr] else []
  let native := cEmitNativeRefs host abi (16 * site + 1) (.branchTarget site)
    (if x.savedPsr then .savedTrapPsr site else .cpuPsr)
    x.sourceIp ((x.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32)
    (1#32 <<< @TAKEN_SHIFT@#32) 0
  let bookkeeping := [.st8I32 1 .groupStart] ++ extractRi x.extract @RI_SHIFT@ ++
    [.extrlI64I32 2 (.guard 1), .stTempI32 2 .faultSlot] ++
      andIR .psr .psr (~~~(3#64 <<< @RI_SHIFT@#64)) ++ moveIR .ip target
  let terminal := cExit host abi (16 * site + 2) x.chaining.exitOptions
  let code := setup ++ cSuccess host abi (16 * site) x ++ psrRead ++ native.map GenericIR.generic ++
    bookkeeping ++ terminal.map GenericIR.generic
  ⟨!x.hasSkip, ⟨x.chaining.allocated.val, code⟩⟩

def indirect (abi : Abi) (site : Nat) (x : CompleteInputs) (reg : Fin 8) : CompleteResult :=
  let target := TcgValue.branchTarget site
  let code := [.andI64 target (.br reg) (.literal 0xfffffffffffffff0#64)] ++
    success abi (16 * site) x ++
    (if x.savedPsr then [.ldI64 (.savedTrapPsr site) .savedPsr] else []) ++
    (emitNativeRefs abi (16 * site + 1) (.branchTarget site)
      (if x.savedPsr then .savedTrapPsr site else .cpuPsr)
      x.sourceIp ((x.completionSlot.zeroExtend 32 &&& 3#32) <<< 2#32) 1 0).map GenericIR.generic ++
    [.st8I32 1 .groupStart] ++ extractRi x.extract 41 ++
    [.extrlI64I32 2 (.guard 1), .stTempI32 2 .faultSlot,
     .andI64 .psr .psr (.literal (~~~(3#64 <<< 41#64))), .movI64 .ip target] ++
    (exit abi (16 * site + 2) x.chaining.exitOptions).map GenericIR.generic
  ⟨!x.hasSkip, ⟨x.chaining.allocated.val, code⟩⟩

theorem indirectGeneratorPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) (reg : Fin 8) : cIndirect host abi site x reg = indirect abi site x reg := by
  have plainRi : plainAndMask (~~~(3#64 <<< 41#64)) := by unfold plainAndMask; decide
  have aligned : plainAndMask (~~~(16#64 - 1)) := by unfold plainAndMask; decide
  simp only [cIndirect, indirect]
  rw [andIR_plain _ _ _ plainRi, andIR_plain _ _ _ aligned]
  simp [successPublication, nativeRefsPublication, exitPublication, moveIR, List.append_assoc]

end IA64Branch.ChainEmission
