/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64SetfPublication

open IA64Alu FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

def format (op : Opcode) : Form :=
  .fpTransfer 6 (match op with
    | .SETF_D => 31 | .SETF_S => 30 | .SETF_SIG => 28 | .SETF_EXP => 29)

private def decode : Opcode → Word → Word → Word → BitVec 2 → Observation
  | .SETF_D => bundleSETF_D | .SETF_S => bundleSETF_S
  | .SETF_SIG => bundleSETF_SIG | .SETF_EXP => bundleSETF_EXP

private theorem assigned (op : Opcode) (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format op) low high index) :
    decode op low high ip index =
      aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high ip index := by
  cases op
  · exact SETF_D_assigned _ _ _ _ encoding
  · exact SETF_S_assigned _ _ _ _ encoding
  · exact SETF_SIG_assigned _ _ _ _ encoding
  · exact SETF_EXP_assigned _ _ _ _ encoding

structure Context where
  banks : IA64FpPublication.Cache
  cache : IA64FpBitwise.Cache
  caps : Capabilities

private def cBanks (f : Context) (r : BitVec 7) : List IA64FpPublication.LocalOp :=
  let sets := IA64FpPublication.cBank r
  IA64FpPublication.cDisabledOps sets f.banks.enabled ++
    IA64FpPublication.cRotationOps sets f.banks.rotatingSynced

private def bankSpec (f : Context) (r : BitVec 7) : List IA64FpPublication.LocalOp :=
  let sets := IA64FpPublication.referenceBank r
  IA64FpPublication.referenceDisabledOps sets f.banks.enabled ++
    IA64FpPublication.referenceRotationOps sets f.banks.rotatingSynced

private theorem banks_match (f : Context) (r : BitVec 7) : cBanks f r = bankSpec f r := by
  simp only [cBanks, bankSpec, IA64FpPublication.bank_matches, IA64FpPublication.disabled_match,
    IA64FpPublication.rotation_match]

def cBundle (s : IA64Slot.State) (o : AluSlotOptions) (f : Context) (host : IA64HelperEmitters.Host)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode) (low high ip : Word)
    (index : BitVec 2) : Option (List (IA64FpBitwise.SlotPublished Published)) :=
  let wire := decode op low high ip index
  let d := emittedRecord wire
  let dst : BitVec 7 := wire.extractLsb' 210 7
  let src : BitVec 7 := wire.extractLsb' 202 7
  if wire.getLsbD 394 then
    let body := cPublished host abi (site + 8) f.caps f.cache dst src op
    IA64FpBitwise.publishSlotProgram (IA64FpPublication.cTail host abi) o d exit site
      (IA64FpBitwise.cProgram s o d (dst ≤ 1) (cBanks f dst) body)
  else none

def expectedBundle (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (abi : Abi) (exit : ExitOptions) (site : Nat) (op : Opcode) (low high ip : Word)
    (index : BitVec 2) : Option (List (IA64FpBitwise.SlotPublished Published)) :=
  let wire := aBundle reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high ip index
  let d := emittedRecord wire
  let dst : BitVec 7 := wire.extractLsb' 210 7
  let src : BitVec 7 := wire.extractLsb' 202 7
  let body := expectedPublished abi (site + 8) f.caps f.cache dst src op
  IA64FpBitwise.publishSlotProgram (IA64FpPublication.expectedTailBuilder abi) o d exit site
    (IA64FpBitwise.expectedProgram s o d (dst = 0 ∨ dst = 1) (bankSpec f dst) body)

theorem bundlePublication (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (op : Opcode) (low high ip : Word) (index : BitVec 2)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format op) low high index) :
    cBundle s o f host abi exit site op low high ip index =
      expectedBundle s o f abi exit site op low high ip index ∧
      (cBundle s o f host abi exit site op low high ip index).isSome = true := by
  have mark := (aBundle_present reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
    (format op) low high ip index).mpr encoding
  have eq : cBundle s o f host abi exit site op low high ip index =
      expectedBundle s o f abi exit site op low high ip index := by
    simp only [cBundle, expectedBundle, assigned op _ _ _ _ encoding, mark, if_true,
      bodyPublication, IA64FpPublication.tail_matches, banks_match]
    rw [IA64FpBitwise.programs_match _ _ _ _ _ (IA64FpBitwise.fixedRegister _)]
  exact ⟨eq, eq.symm ▸ IA64FpBitwise.expectedProgram_supported _ _ _ _ _ _ _ _ _⟩

theorem bundleAndSingleValue :
  (∀ (s : IA64Slot.State) (o : IA64Alu.AluSlotOptions) (f : IA64SetfPublication.Context)
  (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions)
  (site : Nat) (op : IA64SetfPublication.Opcode) (low high ip : BitVec 64) (index : BitVec 2),
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format op) low high index →
  cBundle s o f host abi exit site op low high ip index =
    expectedBundle s o f abi exit site op low high ip index ∧
  (cBundle s o f host abi exit site op low high ip index).isSome = true) ∧
(∀ raw : BitVec 32, cSingleFastValue raw = singleFastValueSpec raw) :=
  ⟨bundlePublication, singleFastValue_matches⟩

end IA64SetfPublication
