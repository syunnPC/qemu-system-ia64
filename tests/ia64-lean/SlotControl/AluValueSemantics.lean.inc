/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

private theorem readWriteArg (v : Values) (a : ValueArgument) :
    write (read v a) v a = v ∨ (∃ word, a = .constant word ∨ a = .immediate word) := by
  cases a <;> simp [read, write]
  all_goals
    funext q
    unfold write
    split <;> simp_all

private theorem moveValue (v : Values) (out input : ValueArgument)
    (outReg : (∀ w, out ≠ .constant w ∧ out ≠ .immediate w)) :
    execute v (moveSpec out input) = some (write (read v input) v out) := by
  unfold moveSpec
  split
  · subst input
    rcases readWriteArg v out with ok | ⟨w, bad⟩
    · simp [execute, ok]
    · exact False.elim (bad.elim (outReg w).1 (outReg w).2)
  · rfl

private theorem complementValue (caps : ValueCapabilities) (v : Values)
    (out src : ValueArgument) :
    execute v (irValueSpec caps (.not, [out, src])) =
      some (write (~~~read v src) v out) := by
  simp only [irValueSpec]
  split
  · rfl
  · change some (write (read v src ^^^ (-1 : Word)) v out) = _
    have complement (x : Word) : x ^^^ (-1 : Word) = ~~~x := by bv_decide
    rw [complement]

set_option maxRecDepth 2048 in
private theorem lowImmediateMaskCheck :
    ∀ hi lo : Fin 16,
    let mask := (BitVec.ofNat 8 (hi.val * 16 + lo.val)).signExtend 64
    (mask &&& (mask + 1)) = 0 →
      
        ((1#64 <<< BitVec.ofNat 64 (firstUnset mask)) - 1#64) = mask := by decide

private theorem lowImmediateMask (i : BitVec 8) :
    let mask := i.signExtend 64
    (mask &&& (mask + 1)) = 0 →
      ((1#64 <<< BitVec.ofNat 64 (firstUnset mask)) - 1#64) = mask := by
  let hi : Fin 16 := ⟨i.toNat / 16, by have := i.isLt; omega⟩
  let lo : Fin 16 := ⟨i.toNat % 16, Nat.mod_lt _ (by decide)⟩
  have eq : BitVec.ofNat 8 (hi.val * 16 + lo.val) = i := by
    have number := Nat.mod_add_div i.toNat 16
    dsimp only [hi, lo]
    rw [Nat.mul_comm, Nat.add_comm, number]
    simp
  simpa only [eq] using lowImmediateMaskCheck hi lo

private theorem immediateAndValue (caps : ValueCapabilities) (v : Values)
    (out src : ValueArgument) (imm : BitVec 8)
    (h : ∀ w, out ≠ .constant w ∧ out ≠ .immediate w) :
    let mask := imm.signExtend 64
    execute v (irValueSpec caps (.andi, [out, src, .immediate mask])) =
      some (write (read v src &&& mask) v out) := by
  dsimp only
  simp only [irValueSpec, andImmediate]
  split
  · rename_i zero
    simp only [zero, moveValue v out _ h, readConst]
    have reduce (a : Word) : a &&& 0#64 = 0#64 := by bv_decide
    exact congrArg (fun x => some (write x v out)) (reduce (read v src)).symm
  split
  · rename_i ones
    rw [moveValue v out _ h, ones]
    have reduce (a : Word) : a &&& (-1 : Word) = a := by bv_decide
    exact congrArg (fun x => some (write x v out)) (reduce (read v src)).symm
  split
  · rename_i contiguous
    have exactMask := lowImmediateMask imm contiguous.1
    simp only [one, execute, operate, Option.bind_some, extract]
    rw [exactMask]
    have noShift (x : Word) : x >>> 0#64 = x := by bv_decide
    exact congrArg (fun x => some (write (x &&& imm.signExtend 64) v out)) (noShift (read v src))
  · rfl

end IA64Alu.ValueEffects

namespace IA64Alu.ValueEffects
open FullDecodeSpec (Word)

private theorem immediateOrValue (caps : ValueCapabilities) (v : Values)
    (out src : ValueArgument) (mask : Word)
    (h : ∀ w, out ≠ .constant w ∧ out ≠ .immediate w) :
    execute v (irValueSpec caps (.ori, [out, src, .immediate mask])) =
      some (write (read v src ||| mask) v out) := by
  have ones (a : Word) : a ||| (-1 : Word) = -1 := by bv_decide
  have zero (a : Word) : a ||| (0 : Word) = a := by bv_decide
  simp only [irValueSpec]
  split
  · rename_i allOnes
    rw [moveValue v out _ h, readConst, allOnes, ones]
  unfold zeroFold
  split
  · rename_i allZero
    rw [moveValue v out _ h, allZero, zero]
  · rfl

private theorem immediateXorValue (caps : ValueCapabilities) (v : Values)
    (out src : ValueArgument) (mask : Word)
    (h : ∀ w, out ≠ .constant w ∧ out ≠ .immediate w) :
    execute v (irValueSpec caps (.xori, [out, src, .immediate mask])) =
      some (write (read v src ^^^ mask) v out) := by
  have ones (a : Word) : a ^^^ (-1 : Word) = ~~~a := by bv_decide
  have zero (a : Word) : a ^^^ (0 : Word) = a := by bv_decide
  simp only [irValueSpec]
  split
  · rename_i complement
    rw [complement.1, ones]
    rfl
  unfold zeroFold
  split
  · rename_i allZero
    rw [moveValue v out _ h, allZero, zero]
  · rfl

end IA64Alu.ValueEffects
