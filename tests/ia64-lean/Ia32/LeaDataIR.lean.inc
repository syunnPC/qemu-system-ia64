/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

inductive LeaRef where
  | reg (index : BitVec 3)
  | accumulator
  | data
  | constant (value : BitVec 64)
  deriving DecidableEq

inductive LeaOp where
  | mov (dest source : LeaRef)
  | add (dest left right : LeaRef)
  | shift (dest source : LeaRef) (count : Nat)
  | deposit (dest old source : LeaRef) (offset width : Nat)
  | extract (dest source : LeaRef) (offset width : Nat)
  | andImmediate (dest source : LeaRef) (mask : BitVec 64)
  deriving DecidableEq

def leaLowPart (hasExtract : Nat → Bool) (dest source : LeaRef) (width : Nat) : LeaOp :=
  if hasExtract width then .extract dest source 0 width
  else .andImmediate dest source ((1 <<< width) - 1)

def cLeaAddressOps (parts : BitVec 64) : LeaRef × List LeaOp :=
  let base := parts.extractLsb' 36 4
  let index := parts.extractLsb' 40 4
  let scale := (parts.extractLsb' 44 2).toNat
  let displacement := (parts.extractLsb' 0 32).signExtend 64
  let first : Option LeaRef × List LeaOp :=
    if index = 15 then
      if base = 15 then (none, []) else (some (.reg (base.setWidth 3)), [])
    else
      let input := LeaRef.reg (index.setWidth 3)
      let (scaled, scaleOps) := if scale = 0 then (input, [])
        else (LeaRef.accumulator, [LeaOp.shift .accumulator input scale])
      if base = 15 then (some scaled, scaleOps)
      else (some .accumulator, scaleOps ++ [.add .accumulator scaled (.reg (base.setWidth 3))])
  match first with
  | (none, _) => (.accumulator, [.mov .accumulator (.constant displacement)])
  | (some previous, ops) =>
    if displacement = 0 then (previous, ops)
    else (.accumulator, ops ++ [.add .accumulator previous (.constant displacement)])

def cLeaDataOps (hasExtract : Nat → Bool) (form : BitVec 16) (address32 : Bool)
    (parts : BitVec 64) : Option (List LeaOp) :=
  if form.getLsbD 5 && !form.getLsbD 6 then
    let (source, ops) := cLeaAddressOps parts
    let dest := LeaRef.reg (form.extractLsb' 0 3)
    let final := if form.extractLsb' 3 2 = 1 then LeaOp.deposit dest dest .data 0 16
      else leaLowPart hasExtract dest .data 32
    some (ops ++ [leaLowPart hasExtract .data source (if address32 then 32 else 16), final])
  else none

structure LeaTemps where
  regs : BitVec 3 → BitVec 64
  accumulator : BitVec 64
  data : BitVec 64

private def LeaTemps.read (temps : LeaTemps) : LeaRef → BitVec 64
  | .reg index => temps.regs index
  | .accumulator => temps.accumulator
  | .data => temps.data
  | .constant value => value

private def LeaTemps.write (temps : LeaTemps) : LeaRef → BitVec 64 → LeaTemps
  | .reg index, value => { temps with regs := fun reg => if reg = index then value else temps.regs reg }
  | .accumulator, value => { temps with accumulator := value }
  | .data, value => { temps with data := value }
  | .constant _, _ => temps

private def LeaOp.run (temps : LeaTemps) : LeaOp → LeaTemps
  | .mov dest source => temps.write dest (temps.read source)
  | .add dest left right => temps.write dest (temps.read left + temps.read right)
  | .shift dest source count => temps.write dest (temps.read source <<< count)
  | .deposit dest old source offset width =>
    let mask : BitVec 64 := ((1 <<< width) - 1) <<< offset
    temps.write dest ((temps.read old &&& ~~~mask) ||| ((temps.read source <<< offset) &&& mask))
  | .extract dest source offset width =>
    temps.write dest ((temps.read source >>> offset) &&& ((1 <<< width) - 1))
  | .andImmediate dest source mask => temps.write dest (temps.read source &&& mask)

private theorem leaLowPart_run (canExtract : Nat → Bool) (temps : LeaTemps)
    (dest source : LeaRef) (width : Nat) :
    (leaLowPart canExtract dest source width).run temps =
      temps.write dest (temps.read source &&& ((1 <<< width) - 1)) := by
  unfold leaLowPart
  split <;> simp [LeaOp.run]

private theorem rawTruncation16 (word : BitVec 64) :
    word &&& 0xffff = (word.extractLsb' 0 16).zeroExtend 64 := by bv_decide

private theorem rawTruncation32 (word : BitVec 64) :
    word &&& 0xffffffff = (word.extractLsb' 0 32).zeroExtend 64 := by bv_decide

end IA64.IA32Logic
/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

private theorem leaAddressOps_run (temps : LeaTemps) (parts : BitVec 64) :
    let (ref, ops) := cLeaAddressOps parts
    (ops.foldl LeaOp.run temps).read ref =
      effectiveOffsetSpec temps.regs parts := by
  unfold cLeaAddressOps effectiveOffsetSpec registerContribution offsetScale
  generalize parts.extractLsb' 36 4 = base
  generalize parts.extractLsb' 40 4 = index
  generalize parts.extractLsb' 44 2 = scale
  generalize ((parts.extractLsb' 0 32).signExtend 64 : BitVec 64) = displacement
  have scaleFits : scale.toNat < 256 := by have bound := scale.isLt; omega
  by_cases ni : index = 15#4 <;> by_cases nb : base = 15#4 <;>
    by_cases ns : scale.toNat = 0 <;> by_cases nd : displacement = 0#64 <;>
    simp [ni, nb, ns, nd, LeaOp.run, LeaTemps.read, LeaTemps.write, Nat.mod_eq_of_lt scaleFits, BitVec.add_comm]

private theorem leaAddressOps_regs (temps : LeaTemps) (parts : BitVec 64) :
    let (_, ops) := cLeaAddressOps parts
    (ops.foldl LeaOp.run temps).regs = temps.regs := by
  unfold cLeaAddressOps
  generalize parts.extractLsb' 36 4 = base
  generalize parts.extractLsb' 40 4 = index
  generalize (parts.extractLsb' 44 2).toNat = scale
  generalize ((parts.extractLsb' 0 32).signExtend 64 : BitVec 64) = displacement
  by_cases ni : index = 15#4 <;> by_cases nb : base = 15#4 <;>
    by_cases ns : scale = 0 <;> by_cases nd : displacement = 0#64 <;>
    simp [ni, nb, ns, nd, LeaOp.run, LeaTemps.read, LeaTemps.write]

private theorem leaFinalWrite_word (width : BitVec 2) (reg : BitVec 3)
    (old word : BitVec 64) (hw : width = 1 ∨ width = 2) :
    (if width = 1 then (old &&& 0xffffffffffff0000) ||| (word &&& 0xffff)
      else word &&& 0xffffffff) = writeRegister width reg old word := by
  unfold writeRegister highByte
  bv_decide

end IA64.IA32Logic


namespace IA64.IA32Logic

theorem leaDataOps_run (canExtract : Nat → Bool) (temps : LeaTemps)
    (form : BitVec 16) (address32 : Bool) (parts : BitVec 64)
    (enabled : form.getLsbD 5 = true) (unlocked : form.getLsbD 6 = false)
    (width : form.extractLsb' 3 2 = 1 ∨ form.extractLsb' 3 2 = 2) :
    (cLeaDataOps canExtract form address32 parts).map
      (fun seq => (seq.foldl LeaOp.run temps).regs) =
      some fun readReg =>
        let dest := form.extractLsb' 0 3
        let word := effectiveOffsetSpec temps.regs parts
        let narrowed := if address32 then word &&& 0xffffffff else word &&& 0xffff
        if readReg = dest then writeRegister (form.extractLsb' 3 2) dest (temps.regs dest) narrowed
        else temps.regs readReg := by
  have val := leaAddressOps_run temps parts
  have regs := leaAddressOps_regs temps parts
  unfold cLeaDataOps
  generalize hp : cLeaAddressOps parts = state at val regs ⊢
  obtain ⟨source, ops⟩ := state
  dsimp only at val regs
  simp only [enabled, unlocked, Bool.not_false, Bool.and_self, if_true, Option.map_some,
    List.foldl_append, List.foldl_cons, List.foldl_nil]
  cases address32 <;> rcases width with h | h
  all_goals simp only [h, Bool.false_eq_true, if_false, if_true, BitVec.reduceEq, Option.map, List.foldl_append, List.foldl_cons, List.foldl_nil, leaLowPart_run, val]
  all_goals simp [LeaOp.run, LeaTemps.read, LeaTemps.write, regs, leaLowPart_run,
      ← leaFinalWrite_word (1#2) _ _ _ (Or.inl rfl),
      ← leaFinalWrite_word (2#2) _ _ _ (Or.inr rfl)]

end IA64.IA32Logic
