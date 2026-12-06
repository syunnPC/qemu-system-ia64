/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64XmaPublication

open IA64Alu FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

def format : Opcode → Form
  | .XMA_L => .f2 0 false
  | .XMA_H => .f2 3 false
  | .XMA_HU => .f2 2 false
  | .XMPY_HU => .f2 2 true

private def decode : Opcode → Word → Word → Word → BitVec 2 → Observation
  | .XMA_L => bundleXMA_L
  | .XMA_H => bundleXMA_H
  | .XMA_HU => bundleXMA_HU
  | .XMPY_HU => bundleXMPY_HU

private theorem decode_matches (op : Opcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) (decode op) := by
  cases op
  · exact XMA_L_complete
  · exact XMA_H_complete
  · exact XMA_HU_complete
  · exact XMPY_HU_complete

structure Context where
  banks : IA64FpPublication.Cache
  cache : Cache
  scalarCaps : IA64FpBitwise.Capabilities
  wideCaps : Capabilities

private def registers (wire : Observation) : Registers :=
  ⟨wire.extractLsb' 210 7, wire.extractLsb' 202 7, wire.extractLsb' 194 7, wire.extractLsb' 186 7⟩

private def bankAccess (bank : BitVec 7 → BitVec 2) (i : Registers) : BitVec 2 :=
  ((bank i.addend ||| bank i.left) ||| bank i.right) ||| bank i.target

private def cBanks (f : Context) (i : Registers) : List IA64FpPublication.LocalOp :=
  let banks := bankAccess IA64FpPublication.cBank i
  IA64FpPublication.cDisabledOps banks f.banks.enabled ++
    IA64FpPublication.cRotationOps banks f.banks.rotatingSynced

private def bankSpec (f : Context) (i : Registers) : List IA64FpPublication.LocalOp :=
  let used := bankAccess IA64FpPublication.referenceBank i
  IA64FpPublication.referenceDisabledOps used f.banks.enabled ++
    IA64FpPublication.referenceRotationOps used f.banks.rotatingSynced

private theorem bankSchedule_matches (f : Context) (i : Registers) :
    cBanks f i = bankSpec f i := by
  have banks : IA64FpPublication.cBank = IA64FpPublication.referenceBank :=
    funext IA64FpPublication.bank_matches
  simp only [cBanks, bankSpec, banks, IA64FpPublication.disabled_match, IA64FpPublication.rotation_match]

def cBundle (s : IA64Slot.State) (o : AluSlotOptions) (f : Context) (host : IA64HelperEmitters.Host)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode) (low high ip : Word)
    (index : BitVec 2) : Option (List (IA64FpBitwise.SlotPublished Published)) :=
  let wire := decode op low high ip index
  let d := emittedRecord wire
  let regs := registers wire
  if wire.getLsbD 394 then
    let body := cPublished host abi (site + 8) f.scalarCaps f.wideCaps f.cache op regs
    IA64FpBitwise.publishSlotProgram (IA64FpPublication.cTail host abi) o d exit site
      (IA64FpBitwise.cProgram s o d (regs.target ≤ 1) (cBanks f regs) body)
  else none

def expectedBundle (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode) (low high ip : Word)
    (index : BitVec 2) : Option (List (IA64FpBitwise.SlotPublished Published)) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high ip index
  let d := emittedRecord wire
  let regs := registers wire
  if wire.getLsbD 394 then
    let body := expectedPublished abi (site + 8) f.scalarCaps f.wideCaps f.cache op regs
    IA64FpBitwise.publishSlotProgram (IA64FpPublication.expectedTailBuilder abi) o d exit site
      (IA64FpBitwise.expectedProgram s o d (regs.target = 0 ∨ regs.target = 1) (bankSpec f regs) body)
  else none

theorem bundlePublication (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2) :
    cBundle s o f host abi exit site op low high ip index =
      expectedBundle s o f abi exit site op low high ip index ∧
      (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high index →
       (cBundle s o f host abi exit site op low high ip index).isSome = true) := by
  have same :
      cBundle s o f host abi exit site op low high ip index =
        expectedBundle s o f abi exit site op low high ip index := by
    simp only [cBundle, expectedBundle, (decode_matches op low high ip index).1,
      IA64FpPublication.tail_matches, bodyPublication, bankSchedule_matches]
    rw [IA64FpBitwise.programs_match _ _ _ _ _ (IA64FpBitwise.fixedRegister _)]
  refine ⟨same, ?_⟩
  intro admitted
  have mark := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (format op) low high ip index).mpr admitted
  simp only [same, expectedBundle, mark, if_true]
  exact IA64FpBitwise.expectedProgram_supported _ _ _ _ _ _ _ _ _

end IA64XmaPublication
