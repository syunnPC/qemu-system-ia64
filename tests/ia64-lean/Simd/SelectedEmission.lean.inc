/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission
set_option maxHeartbeats 3000000

open IA64Alu IA64Add FullDecodeSpec FullDecodeImplementation
open IA64GenericTail (Abi ExitOptions)

def helperMedia : HelperOpcode → MediaForm
  | .pavgsub1 => .pavgsub1
  | .pavgsub2 => .pavgsub2
  | .pack2sss => .pack2_sss
  | .pack2uss => .pack2_uss
  | .pack4sss => .pack4_sss
  | .pmpy2l => .pmpy2_l
  | .pmpy2r => .pmpy2_r
  | .pmpysh2 => .pmpysh2
  | .pmpysh2u => .pmpysh2_u

inductive PackedOpcode where
  | sad1
  | helper (op : HelperOpcode)
  | average (halfword : Bool)
  | mix (width : LaneWidth) (left : Bool)
  | unpack (width : LaneWidth) (low : Bool)

def media : PackedOpcode → MediaForm
  | .sad1 => .psad1
  | .helper opcode => helperMedia opcode
  | .average false => .pavg1
  | .average true => .pavg2
  | .mix .byte true => .mix1_l
  | .mix .byte false => .mix1_r
  | .mix .halfword true => .mix2_l
  | .mix .halfword false => .mix2_r
  | .mix .word true => .mix4_l
  | .mix .word false => .mix4_r
  | .unpack .byte true => .unpack1_l
  | .unpack .byte false => .unpack1_h
  | .unpack .halfword true => .unpack2_l
  | .unpack .halfword false => .unpack2_h
  | .unpack .word true => .unpack4_l
  | .unpack .word false => .unpack4_h

def cPackedData (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (i : IA64Tcg.Slot) (extract32 : Bool) : PackedOpcode → List SlotBookkeeping
  | .sad1 => cPairData host abi site false i.dst i.r2 i.r3
  | .helper opcode => cDataOps host abi site opcode i.dst i.r2 i.r3 i.imm
  | .average halfword => cAverage site halfword i.dst i.r2 i.r3 i.imm
  | .mix width left => cMix site width left extract32 i.dst i.r2 i.r3
  | .unpack width low => cUnpack site width low extract32 i.dst i.r2 i.r3

def packedData (abi : Abi) (site : Nat) (i : IA64Tcg.Slot) (extract32 : Bool) :
    PackedOpcode → List SlotBookkeeping
  | .sad1 => pairData abi site false i.dst i.r2 i.r3
  | .helper opcode => dataOps abi site opcode i.dst i.r2 i.r3 i.imm
  | .average halfword => average site halfword i.dst i.r2 i.r3 i.imm
  | .mix width left => mix site width left extract32 i.dst i.r2 i.r3
  | .unpack width low => unpack site width low extract32 i.dst i.r2 i.r3

theorem packedDataPublication (host : IA64HelperEmitters.Host) (abi : Abi)
    (site : Nat) (i : IA64Tcg.Slot) (extract32 : Bool) (opcode : PackedOpcode) :
    cPackedData host abi site i extract32 opcode = packedData abi site i extract32 opcode := by
  cases opcode <;> simp [cPackedData, packedData, dataEmission, pairDataPublication, averageEmission, mixPublication, unpackPublication]

def cBinaryBody (o : AluSlotOptions) (i : IA64Tcg.Slot) (data : List SlotBookkeeping) :
    List PublishedAluOp :=
  data.map .bookkeeping ++
  ((cOrdinaryPackedNaT (.binary .base .left .right) i.dst i.r2 i.r3
    o.masksClear o.masksSet o.masksDirty).flatMap (cIrValue o.valueCaps ∘ bindNaTOp)).map .value

def binaryBody (o : AluSlotOptions) (i : IA64Tcg.Slot) (data : List SlotBookkeeping) :
    List PublishedAluOp :=
  data.map .bookkeeping ++
  ((ordinaryPackedNaTSpec (.binary .base .left .right) i.dst i.r2 i.r3
    o.masksClear o.masksSet o.masksDirty).flatMap (irValueSpec o.valueCaps ∘ bindNaTOp)).map .value

theorem binaryBodyPublication (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (data : List SlotBookkeeping) :
    cBinaryBody o i data = binaryBody o i data := by
  have lowering : cIrValue o.valueCaps = irValueSpec o.valueCaps :=
    funext (irValue_match o.valueCaps)
  simp [cBinaryBody, binaryBody, packedOrdinary_match, lowering]

def cBody (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (opcode : PackedOpcode)
    (o : AluSlotOptions) (i : IA64Tcg.Slot) : List PublishedAluOp :=
  cBinaryBody o i (cPackedData host abi (16 * site + 13) i (o.valueCaps.supportsLowExtract 32) opcode)

def body (abi : Abi) (site : Nat) (opcode : PackedOpcode)
    (o : AluSlotOptions) (i : IA64Tcg.Slot) : List PublishedAluOp :=
  binaryBody o i (packedData abi (16 * site + 13) i (o.valueCaps.supportsLowExtract 32) opcode)

theorem bodyPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (opcode : PackedOpcode) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    cBody host abi site opcode o i = body abi site opcode o i := by
  simp [cBody, body, binaryBodyPublication, packedDataPublication]

-- The frame/qualification skeleton has exactly one value position when
-- issue is live. Its symbolic value is substituted before publication.
def valuePosition : IrValueInsn := ⟨.mov, []⟩

def replaceBody (body : List PublishedAluOp) : List PublishedAluOp → List PublishedAluOp :=
  List.flatMap fun op => match op with
    | .value _ => body
    | .bookkeeping _ => [op]

def cSlot (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (opcode : PackedOpcode) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    Option (List PublishedAluOp) :=
  (publishSlot (sourceTail host abi) o exit site (cSlotProgram s o i [valuePosition] none)).map
    (replaceBody (cBody host abi site opcode o i))

def slot (abi : Abi) (exit : ExitOptions) (site : Nat) (opcode : PackedOpcode)
    (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) : Option (List PublishedAluOp) :=
  (publishSlot (expectedTail abi) o exit site (slotSpec s o i [valuePosition] none)).map
    (replaceBody (body abi site opcode o i))

theorem slotPublication (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions)
    (site : Nat) (opcode : PackedOpcode) (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot)
    (flags : i.malformed = false ∧ i.illegalPlacement = false ∧
      i.reservedField = false ∧ i.missingFeature = false) :
    cSlot host abi exit site opcode s o i = slot abi exit site opcode s o i := by
  simp [cSlot, slot, slotProgram_match _ _ _ _ _ flags, sourceTail_matches, bodyPublication]

theorem slotTotal (abi : Abi) (exit : ExitOptions) (site : Nat) (opcode : PackedOpcode)
    (s : IA64Slot.State) (o : AluSlotOptions) (i : IA64Tcg.Slot) :
    (slot abi exit site opcode s o i).isSome = true := by
  have supported := slotSupported (expectedTail abi) s o exit site i [valuePosition] none
  simpa [slot] using supported

def cBundle (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (opcode : PackedOpcode) (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) : Option (List PublishedAluOp) :=
  let wire := mediaWire (media opcode) low high ip index
  if wire.getLsbD 394 then
    cSlot host abi exit site opcode s {o with nextGroup := cStop (templateBits low) index}
      (projectedMedia (media opcode) wire)
  else none

noncomputable def publishedPacked (opcode : PackedOpcode) : Prop := by
  classical
  exact
    ∀ (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
      (s : IA64Slot.State) (o : AluSlotOptions) (low high ip : Word) (index : BitVec 2),
    let actual := cBundle host abi exit site opcode s o low high ip index
    let expected := if mediaEncoding (media opcode) low high index then
      slot abi exit site opcode s {o with nextGroup := templateAddStop (templateBits low) index}
        (sdmMediaRecord (media opcode) (slotBits low high index) ip index)
      else none
    actual = expected ∧ (mediaEncoding (media opcode) low high index → actual.isSome = true)

theorem bundlePublication (opcode : PackedOpcode) : publishedPacked opcode := by
  intro host abi exit site s o low high ip index
  obtain ⟨wire, presence⟩ := mediaWireContract (media opcode) low high ip index
  by_cases admitted : mediaEncoding (media opcode) low high index
  · have live := presence.mpr admitted
    let i := sdmMediaRecord (media opcode) (slotBits low high index) ip index
    have decoded : projectedMedia (media opcode) (mediaWire (media opcode) low high ip index) = i := by
      rw [wire]
      obtain ⟨valid, bounded, unit, bits⟩ := admitted
      simp only [aBundle, if_pos (And.intro valid bounded), aOpcode, if_pos (And.intro unit bits)]
      exact mediaWireFields _ _ _ _ _
    have stop := emittedStop_matches (templateBits low) index admitted.1
    have flags : i.malformed = false ∧ i.illegalPlacement = false ∧
        i.reservedField = false ∧ i.missingFeature = false := ⟨rfl, rfl, rfl, rfl⟩
    simp only [cBundle, live, if_true, if_pos admitted, decoded, stop, slotPublication _ _ _ _ _ _ _ _ flags,
      slotTotal, and_self, implies_true]
    exact ⟨rfl, True.intro⟩
  · have dead : (mediaWire (media opcode) low high ip index).getLsbD 394 = false := by
      cases live : (mediaWire (media opcode) low high ip index).getLsbD 394
      · rfl
      · exact False.elim (admitted (presence.mp live))
    simp only [cBundle, dead, Bool.false_eq_true, if_false, if_neg admitted]
    exact ⟨True.intro, fun impossible => False.elim (admitted impossible)⟩

end IA64Simd.Emission
