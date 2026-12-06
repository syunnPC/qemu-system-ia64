/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64GetfPublication

open IA64Alu
open IA64FpBitwise (Cache Register Value Primitive Encoding Capabilities PackedTag)
open IA64GenericTail (Abi Operation)

inductive Opcode where
  | GETF_D | GETF_S | GETF_SIG | GETF_EXP
  deriving DecidableEq

def kind : Opcode → Nat
  | .GETF_D => 0 | .GETF_S => 1 | .GETF_SIG => 2 | .GETF_EXP => 3

private def fixedValue (reg : Register) (mode : Nat) : BitVec 64 :=
  if reg = 0 then 0 else
    match mode with
    | 0 => 0x3ff0000000000000 | 1 => 0x3f800000
    | 2 => 1#64 <<< 63#64 | _ => 0xffff

private def expectedOne : Opcode → BitVec 64
  | .GETF_D => 0x3ff0000000000000
  | .GETF_S => 0x3f800000
  | .GETF_SIG => 0x8000000000000000
  | .GETF_EXP => 65535

private theorem fixed_matches (reg : Register) (op : Opcode) :
    fixedValue reg (kind op) = if reg = 0 then 0 else expectedOne op := by
  cases op <;> by_cases zero : reg = 0 <;> simp [fixedValue, kind, expectedOne, zero]

inductive ReadOp where
  | fp (op : Primitive)
  | branchSlow (onNonzero : Bool) (condition : Value)
  | moveGr (dst : Fin 128) (src : Value)
  | call (dst : Fin 128) (src : Register) (mode : Nat)
  | jumpDone | slow | done
  | nat (op : PackedNaTOp)

private def sourceTag (cache : Cache) (r : Register) (site : Nat)
    (which : PackedTag) (format : Encoding) (fixed : BitVec 64) : List Primitive × Value :=
  if r ≤ 1#7 then ([], .literal fixed)
  else if cache.format r = .unknown then
    let tmp := Value.scratch site
    let (bank, bit) := IA64FpBitwise.cBitLocation r
    ([.shri tmp (.tag which bank) bit, .andi tmp tmp 1], tmp)
  else ([], .literal (if cache.format r = format then 1 else 0))

private def maskBit (tag : PackedTag) (r : Register) (site : Nat) : List Primitive × Value :=
  let localValue := Value.scratch site
  let (bank, bit) := IA64FpBitwise.referenceBitLocation r
  ([.shri localValue (.tag tag bank) bit, .andi localValue localValue 1], localValue)

private def expectedTag (cached : Encoding) (r : Register) (site : Nat)
    (which : PackedTag) (format : Encoding) : List Primitive × Value :=
  match cached with
  | .unknown => maskBit which r site
  | .binary | .significand | .nat => ([], .literal (if cached = format then 1 else 0))

private theorem tag_matches (cache : Cache) (r : Register) (site : Nat)
    (which : PackedTag) (format : Encoding) (fixed : BitVec 64) (general : ¬ r ≤ 1#7) :
    sourceTag cache r site which format fixed = expectedTag (cache.format r) r site which format := by
  simp only [sourceTag, if_neg general]
  cases fmt : cache.format r <;> simp [expectedTag, maskBit, IA64FpBitwise.location_matches]

private def cDoubleTest (r : Register) : List Primitive :=
  let (w, bit) := IA64FpBitwise.cBitLocation r
  let rsp := Value.scratch 0
  [.or rsp (.tag .nat w) (.tag .sig w), .or rsp rsp (.tag .extended w),
   .or rsp rsp (.tag .integerOrigin w), .shri rsp rsp bit, .andi rsp rsp 1]

private def expectedDoubleTest (r : Register) : List Primitive :=
  let (bank, bit) := IA64FpBitwise.referenceBitLocation r
  let flags := Value.scratch 0
  [.or flags (.tag .nat bank) (.tag .sig bank), .or flags flags (.tag .extended bank),
   .or flags flags (.tag .integerOrigin bank), .shri flags flags bit, .andi flags flags 1]

private theorem doubleTest_matches (r : Register) :
    cDoubleTest r = expectedDoubleTest r := by
  simp [cDoubleTest, expectedDoubleTest, IA64FpBitwise.location_matches]

private def guardedRead (dst : Fin 128) (r : Register) (mode : Nat) (onNonzero : Bool)
    (check : List Primitive × Value) : List ReadOp :=
  check.1.map .fp ++ [.branchSlow onNonzero check.2, .moveGr dst (.register r), .jumpDone,
    .slow, .call dst r mode, .done]

private def cGeneralValue (cache : Cache) (dst : Fin 128) (r : Register) (mode : Nat) :
    List ReadOp :=
  if mode = 0 then
    if r ≤ 1#7 ∨ cache.format r = .binary then [.moveGr dst (.register r)]
    else if cache.format r = .unknown then guardedRead dst r 0 true (cDoubleTest r, .scratch 0)
    else [.call dst r mode]
  else if mode = 2 then guardedRead dst r mode false (sourceTag cache r 0 .sig .significand 1)
  else [.call dst r mode]

private def expectedGeneralValue (cache : Cache) (dst : Fin 128) (r : Register) :
    Opcode → List ReadOp
  | .GETF_D =>
    match cache.format r with
    | .binary => [.moveGr dst (.register r)]
    | .unknown => guardedRead dst r 0 true (expectedDoubleTest r, .scratch 0)
    | .significand | .nat => [.call dst r 0]
  | .GETF_SIG => guardedRead dst r 2 false (expectedTag (cache.format r) r 0 .sig .significand)
  | .GETF_S => [.call dst r 1]
  | .GETF_EXP => [.call dst r 3]

private theorem generalValue_matches (cache : Cache) (dst : Fin 128) (r : Register)
    (op : Opcode) (general : ¬ r ≤ 1#7) :
    cGeneralValue cache dst r (kind op) = expectedGeneralValue cache dst r op := by
  cases op
  case GETF_SIG =>
    simp only [kind, cGeneralValue, Nat.reduceEqDiff, if_false, if_true,
      expectedGeneralValue, tag_matches cache r 0 .sig .significand 1 general]
  all_goals
    cases fmt : cache.format r <;>
      simp [kind, cGeneralValue, expectedGeneralValue, general, fmt, doubleTest_matches]

private def natClearSource (o : AluSlotOptions) (dst : Fin 128) : List ReadOp :=
  (cPackedConstant false (cPackedNaTFact o.masksClear o.masksSet dst)
    dst o.masksDirty).map .nat

private def natClearSpec (o : AluSlotOptions) (dst : Fin 128) : List ReadOp :=
  (packedClearSetSpec false (packedNaTFactSpec o.masksClear o.masksSet dst)
    dst o.masksDirty).map .nat

private def assignNatSource (o : AluSlotOptions) (dst : Fin 128) (tag : Value) : List ReadOp :=
  (cPackedMasked (cPackedNaTFact o.masksClear o.masksSet dst) dst o.masksDirty
    (if tag = .literal 0 then .constant 0 else if tag = .literal 1 then .constant 1 else .temp 10)
    1 11).map .nat

private def assignNatSpec (o : AluSlotOptions) (dst : Fin 128) (tag : Value) : List ReadOp :=
  (packedMaskedSpec (packedNaTFactSpec o.masksClear o.masksSet dst) dst o.masksDirty
    (if tag = .literal 0 then .constant 0 else if tag = .literal 1 then .constant 1 else .temp 10)
    1 11).map .nat

def cRead (cache : Cache) (o : AluSlotOptions) (dst : Fin 128) (r : Register) (op : Opcode) :
    List ReadOp :=
  if dst = 0 then [] else if r ≤ 1#7 then
    .moveGr dst (.literal (fixedValue r (kind op))) :: natClearSource o dst
  else
    let (setup, flag) := sourceTag cache r 10 .nat .nat 0
    cGeneralValue cache dst r (kind op) ++ setup.map .fp ++ assignNatSource o dst flag

def expectedRead (cache : Cache) (o : AluSlotOptions) (dst : Fin 128) (r : Register) (op : Opcode) :
    List ReadOp :=
  if dst = 0 then [] else if r = 0 ∨ r = 1 then
    .moveGr dst (.literal (if r = 0 then 0 else expectedOne op)) :: natClearSpec o dst
  else
    let (setup, flag) := expectedTag (cache.format r) r 10 .nat .nat
    expectedGeneralValue cache dst r op ++ setup.map .fp ++ assignNatSpec o dst flag

theorem read_matches (cache : Cache) (o : AluSlotOptions) (dst : Fin 128) (r : Register) (op : Opcode) :
    cRead cache o dst r op = expectedRead cache o dst r op := by
  by_cases fixed : r ≤ 1#7
  · have fixedSpec := (IA64FpBitwise.fixedRegister r).mp fixed
    simp only [cRead, expectedRead, if_pos fixed, if_pos fixedSpec, fixed_matches,
      natClearSource, natClearSpec, packedNaTFact_match, packedConstant]
  · have generalSpec : ¬ (r = 0 ∨ r = 1) := fun h => fixed ((IA64FpBitwise.fixedRegister r).mpr h)
    simp only [cRead, expectedRead, if_neg fixed, if_neg generalSpec,
      generalValue_matches cache dst r op fixed, tag_matches cache r 10 .nat .nat 0 fixed,
      assignNatSource, assignNatSpec, packedNaTFact_match, packedMasked]

end IA64GetfPublication

namespace IA64GetfPublication

open IA64Alu
open IA64FpBitwise (Cache Register Value Primitive Capabilities)
open IA64GenericTail (Abi Operation)

private def declaration : IA64HelperEmitters.Declaration :=
  ⟨"getf", .i64, [.env, .i32, .i32], 6⟩

private theorem compiledGetf_matches (host : IA64HelperEmitters.Host) :
    IA64HelperEmitters.compiled_getf host = IA64HelperEmitters.expected declaration := by
  cases host <;> decide

private def cCall (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (dst : Fin 128) (r : Register) (mode : Nat) : List Operation :=
  let wrapper := IA64HelperEmitters.compiled_getf host
  let refs := [IA64GenericTail.Ref.gr dst, .env, .i32 (r.zeroExtend 32),
    .i32 (BitVec.ofNat 32 mode)]
  let bind := fun item : IA64HelperEmitters.Operand =>
    IA64GenericTail.Operand.mk item.conversion (refs[item.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map bind).toList
    (wrapper.inputs.map bind) wrapper.metadata

private def expectedCall (abi : Abi) (site : Nat)
    (dst : Fin 128) (r : Register) (mode : Nat) : List Operation :=
  IA64GenericTail.appendCall abi site [⟨.i64, .gr dst⟩]
    [⟨.ptr, .env⟩, ⟨.i32, .i32 (r.zeroExtend 32)⟩, ⟨.i32, .i32 (BitVec.ofNat 32 mode)⟩]
    (IA64HelperEmitters.expectedMetadata declaration)

private theorem calls_match (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (dst : Fin 128) (r : Register) (mode : Nat) :
    cCall host abi site dst r mode = expectedCall abi site dst r mode := by
  simp only [cCall, expectedCall, compiledGetf_matches, IA64GenericTail.callPublication]
  rfl

inductive Published where
  | fp (op : IA64FpBitwise.IR)
  | value (op : IrValueInsn)
  | branchI64 (onNonzero : Bool) (test : ValueArgument)
  | helper (op : Operation)
  | jumpDone | slow | done

private def bindValue : Value → ValueArgument := IA64FpBitwise.arg

private def bindReadNat (p : PackedNaTOp) : ValueOp × List ValueArgument :=
  match p with
  | .testSelect dst (.temp 10) mask yes no =>
    (.select .tstne, [bindNaTArg dst, bindValue (.scratch 10),
      .constant mask, bindNaTArg yes, bindNaTArg no])
  | op => bindNaTOp op

private def emit (fp : Nat → Primitive → List IA64FpBitwise.IR)
    (value : ValueOp × List ValueArgument → List IrValueInsn)
    (helper : Nat → Fin 128 → Register → Nat → List Operation)
    (site : Nat) : ReadOp → List Published
  | .fp op => (fp site op).map .fp
  | .branchSlow sense test => [.branchI64 sense (bindValue test)]
  | .moveGr dst src => [.value ⟨.mov, [.gr dst, bindValue src]⟩]
  | .call dst r mode => (helper site dst r mode).map .helper
  | .jumpDone => [.jumpDone]
  | .slow => [.slow]
  | .done => [.done]
  | .nat op => (value (bindReadNat op)).map .value

def cPublished (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (caps : Capabilities) (cache : Cache) (o : AluSlotOptions)
    (dst : Fin 128) (r : Register) (op : Opcode) : List Published :=
  (cRead cache o dst r op).zipIdx.flatMap fun (step, index) =>
    emit (IA64FpBitwise.cPrimitive caps) (cIrValue o.valueCaps) (cCall host abi) (site + index) step

def expectedPublished (abi : Abi) (site : Nat) (caps : Capabilities) (cache : Cache) (o : AluSlotOptions)
    (dst : Fin 128) (r : Register) (op : Opcode) : List Published :=
  (expectedRead cache o dst r op).zipIdx.flatMap fun (step, index) =>
    emit (IA64FpBitwise.expectedPrimitive caps) (irValueSpec o.valueCaps) (expectedCall abi)
      (site + index) step

theorem publication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (caps : Capabilities) (cache : Cache) (o : AluSlotOptions)
    (dst : Fin 128) (r : Register) (op : Opcode) :
    cPublished host abi site caps cache o dst r op = expectedPublished abi site caps cache o dst r op := by
  have fp := funext fun i => funext (IA64FpBitwise.primitive_matches caps i)
  have value := funext (irValue_match o.valueCaps)
  have helper := funext fun i => funext fun d => funext fun f => funext (calls_match host abi i d f)
  simp only [cPublished, expectedPublished, read_matches, fp, value, helper]

end IA64GetfPublication
