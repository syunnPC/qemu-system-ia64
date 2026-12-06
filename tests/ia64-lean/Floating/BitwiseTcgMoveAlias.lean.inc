/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpBitwise

open IA64Alu FullDecodeSpec FullDecodeImplementation

def moveEncoding (low high : Word) (index : BitVec 2) : Prop :=
  aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (.f9 0 0x10) low high index ∧
  (slotBits low high index).extractLsb' 13 7 = (slotBits low high index).extractLsb' 20 7

private theorem mergeSourceFields (unit : UnitCode) (raw : Slot) (ip : Word) (index : BitVec 8) :
    let fields := regs (aRecord (.f9 0 0x10) unit raw ip index)
    fields.first = raw.extractLsb' 13 7 ∧ fields.second = raw.extractLsb' 20 7 := by
  dsimp only [regs, aRecord, aR1, aR2, aR3, aQualifier, reg]
  generalize aRecordTail (.f9 0 0x10) raw = tail
  bv_decide

def moveOperands (low high ip : Word) (index : BitVec 2) : Sources :=
  regs (decoder .FMERGE_S low high ip index)

theorem publish_FMOV (s : IA64Slot.State) (o : AluSlotOptions) (f : Context)
    (host : IA64HelperEmitters.Host) (abi : IA64GenericTail.Abi) (exit : IA64GenericTail.ExitOptions)
    (site : Nat) (low high ip : Word) (index : BitVec 2) (assigned : moveEncoding low high index) :
    let actual := cBundle s o f host abi exit site .FMERGE_S low high ip index
    let expected := expectedBundle s o f abi exit site .FMERGE_S low high ip index
    let operands := moveOperands low high ip index
    operands.first = operands.second ∧ actual = expected ∧ actual.isSome = true := by
  have pub := bundlePublication s o f host abi exit site .FMERGE_S low high ip index
  refine ⟨?_, pub.1, pub.2 assigned.1⟩
  have decoder := (decoder_matches .FMERGE_S low high ip index).1
  have valid := And.intro assigned.1.1 assigned.1.2.1
  have form := assigned.1.2.2
  let v := templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index
  let raw := slotBits low high index
  have left := (mergeSourceFields v raw ip (index.zeroExtend 8)).1
  have right := (mergeSourceFields v raw ip (index.zeroExtend 8)).2
  simp only [moveOperands, decoder, encodingForm, aBundle, aOpcode, if_pos valid, if_pos form]
  change (regs (aRecord (.f9 0 16) v raw ip (index.zeroExtend 8))).first =
    (regs (aRecord (.f9 0 16) v raw ip (index.zeroExtend 8))).second
  exact left.trans (assigned.2.trans right.symm)

end IA64FpBitwise
