/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64XmaPublication

abbrev Word := BitVec 64

inductive Format where
  | unknown | binary | sig | nat
  deriving DecidableEq

structure Scan where
  pending : Word
  runtime : Word
  known : Word

private def one (i : Fin 64) : Word := 1#64 <<< i.val

private theorem one_at (i j : Fin 64) : (one i).getLsbD j.val = decide (i = j) := by
  have hj : j.val < 64 := j.isLt
  simp only [one, BitVec.getLsbD_shiftLeft, BitVec.getLsbD_one, hj, decide_true, Bool.true_and]
  by_cases before : j.val < i.val
  · have h : i ≠ j := fun eq => by subst j; omega
    simp only [before, h, decide_true, decide_false, Bool.not_true, Bool.false_and]
  · have atStart : j.val - i.val = 0 ↔ i = j := by
      simp only [Fin.ext_iff]
      omega
    have zeroLt : 0 < 64 := by decide
    simp only [before, decide_false, Bool.not_false, Bool.true_and, atStart, zeroLt, decide_true]

private def cStep (f : Fin 64 → Format) (s : Scan) (i : Fin 64) : Scan :=
  let bit := one i
  ⟨s.pending &&& ~~~bit,
   if f i = .unknown then s.runtime else s.runtime &&& ~~~bit,
   if f i = .sig then s.known ||| bit else s.known⟩

private def scanCorrect (f : Fin 64 → Format) (initial : Word) (s : Scan) : Prop :=
  ∀ i : Fin 64,
    let raw := initial.getLsbD i.val
    let pending := s.pending.getLsbD i.val
    (pending = true → raw = true) ∧
    (s.runtime.getLsbD i.val = (raw && (pending || f i == .unknown))) ∧
    (s.known.getLsbD i.val = (raw && (!pending && f i == .sig)))

private theorem initial_correct (f : Fin 64 → Format) (mask : Word) :
    scanCorrect f mask ⟨mask, mask, 0⟩ := by
  intro idx
  simp only [BitVec.getLsbD_zero]
  cases bit : mask.getLsbD idx.val <;> simp [bit]

theorem scan_step_preserves (f : Fin 64 → Format) (mask : Word) (s : Scan) (i : Fin 64)
    (old : scanCorrect f mask s) (pending : s.pending.getLsbD i.val = true) :
    scanCorrect f mask (cStep f s i) := by
  intro j
  obtain ⟨rawBit, runtime, known⟩ := old j
  by_cases same : i = j
  · subst j
    have active := rawBit pending
    cases fmt : f i <;>
      simp_all only [cStep, BitVec.getLsbD_and, BitVec.getLsbD_or, BitVec.getLsbD_not,
        i.isLt, one_at, decide_true, Bool.true_and, Bool.not_true, Bool.and_false, Bool.false_or,
        Bool.or_true, if_true, if_false, reduceCtorEq, decide_false, eq_self_iff_true,
        Bool.true_eq_false, Bool.false_eq_true, and_true, true_implies] <;> decide
  · simp only [cStep, BitVec.getLsbD_and, BitVec.getLsbD_or, BitVec.getLsbD_not,
      j.isLt, decide_true, one_at, same, decide_false, Bool.not_false,
      Bool.true_and, Bool.and_true, Bool.or_false]
    refine ⟨rawBit, ?_, ?_⟩
    · split <;> simp only [BitVec.getLsbD_and, BitVec.getLsbD_not, j.isLt, one_at, same,
          decide_true, decide_false, Bool.not_false, Bool.true_and, Bool.and_true, runtime]
    · split <;> simp only [BitVec.getLsbD_or, one_at, same, decide_false, Bool.or_false, known]

theorem final_masks (f : Fin 64 → Format) (mask : Word) (s : Scan)
    (invariant : scanCorrect f mask s) (drained : s.pending = 0) (i : Fin 64) :
    s.runtime.getLsbD i.val = (mask.getLsbD i.val && f i == .unknown) ∧
    s.known.getLsbD i.val = (mask.getLsbD i.val && f i == .sig) := by
  obtain ⟨_, runtime, known⟩ := invariant i
  have zero : (0 : Word).getLsbD i.val = false := by simp
  simp only [drained, zero, Bool.false_or, Bool.not_false, Bool.true_and] at runtime known
  exact ⟨runtime, known⟩

private theorem clearLeastSet (pending amount : Word)
    (legal : amount < 64)
    (small : pending &&& ((1#64 <<< amount) - 1) = 0)
    (selected : pending &&& (1#64 <<< amount) = 1#64 <<< amount) :
    pending &&& (pending - 1) = pending &&& ~~~(1#64 <<< amount) := by
  bv_decide

private theorem progresses (pending : Word) (active : pending ≠ 0) :
    (pending &&& (pending - 1)).toNat < pending.toNat := by
  change pending &&& (pending - 1) < pending
  bv_decide

structure LowestBit where
  pick : Word → Fin 64
  earlierZero : ∀ p : Word, p ≠ 0 →
    p &&& ((1#64 <<< BitVec.ofNat 64 (pick p).val) - 1) = 0
  active : ∀ p : Word, p ≠ 0 → p.getLsbD (pick p).val = true

private def sourceStep (layout : Fin 64 → Format) (pick : LowestBit) (s : Scan) : Scan :=
  { cStep layout s (pick.pick s.pending) with pending := s.pending &&& (s.pending - 1) }

private theorem selectedMask (p : Word) (i : Fin 64) (active : p.getLsbD i.val = true) :
    p &&& one i = one i := by
  apply BitVec.eq_of_getLsbD_eq
  intro j legal
  let idx : Fin 64 := ⟨j, legal⟩
  change (p &&& one i).getLsbD idx.val = (one i).getLsbD idx.val
  simp only [BitVec.getLsbD_and, one_at]
  by_cases same : i = idx
  · have on : p.getLsbD idx.val = true := same ▸ active
    simp only [same, on, decide_true, Bool.true_and]
  · simp [same]

private theorem sourceStep_correct (f : Fin 64 → Format) (pick : LowestBit) (s : Scan) (orig : Word)
    (prior : scanCorrect f orig s) (active : s.pending ≠ 0) :
    scanCorrect f orig (sourceStep f pick s) := by
  let i := pick.pick s.pending
  have bits := selectedMask s.pending i (pick.active s.pending active)
  have index : BitVec.ofNat 64 i.val < 64 := by
    change (BitVec.ofNat 64 i.val).toNat < 64
    have bound : i.val < 64 := i.isLt
    simp only [BitVec.toNat_ofNat, Nat.mod_eq_of_lt (show i.val < 2 ^ 64 by omega)]
    exact bound
  have shift : (1#64 <<< BitVec.ofNat 64 i.val) = one i := by
    change (1#64 <<< (BitVec.ofNat 64 i.val).toNat) = one i
    have bound : i.val < 64 := i.isLt
    simp only [BitVec.toNat_ofNat, Nat.mod_eq_of_lt (show i.val < 2 ^ 64 by omega), one]
  have same := clearLeastSet s.pending (BitVec.ofNat 64 i.val) index (pick.earlierZero s.pending active)
    (by rw [shift]; exact bits)
  have next : sourceStep f pick s = cStep f s i := by
    unfold sourceStep cStep
    simp only [same, shift, i]
  rw [next]
  exact scan_step_preserves f orig s i prior (pick.active s.pending active)

def sourceScan (f : Fin 64 → Format) (pick : LowestBit) (s : Scan) : Scan :=
  if _done : s.pending = 0 then s else sourceScan f pick (sourceStep f pick s)
termination_by s.pending.toNat
decreasing_by exact progresses s.pending (by assumption)

private theorem scan_finishes (f : Fin 64 → Format) (pick : LowestBit) (orig : Word)
    (s : Scan) (prior : scanCorrect f orig s) :
    (sourceScan f pick s).pending = 0 ∧ scanCorrect f orig (sourceScan f pick s) := by
  rw [sourceScan]
  split
  · exact ⟨‹_›, prior⟩
  · rename_i active
    exact scan_finishes f pick orig (sourceStep f pick s) (sourceStep_correct f pick s orig prior active)
termination_by s.pending.toNat
decreasing_by exact progresses s.pending (by assumption)

theorem packedFormatMasks (f : Fin 64 → Format) (pick : LowestBit) (mask : Word) (i : Fin 64) :
    let output := sourceScan f pick ⟨mask, mask, 0⟩
    output.runtime.getLsbD i.val = (mask.getLsbD i.val && f i == .unknown) ∧
    output.known.getLsbD i.val = (mask.getLsbD i.val && f i == .sig) := by
  have finished := scan_finishes f pick mask ⟨mask, mask, 0⟩ (initial_correct f mask)
  exact final_masks f mask _ finished.2 finished.1 i

private def assemble (bits : Nat → Bool) : (width : Nat) → BitVec width
  | 0 => 0
  | width + 1 => BitVec.cons (bits width) (assemble bits width)

private theorem assemble_bit (bits : Nat → Bool) (size index : Nat) (bound : index < size) :
    (assemble bits size).getLsbD index = bits index := by
  induction size with
  | zero => omega
  | succ size ih =>
    rw [assemble, BitVec.getLsbD_cons]
    by_cases final : index = size
    · subst index
      rw [if_pos rfl]
    · rw [if_neg final, ih (by omega)]

def expectedMask (f : Fin 64 → Format) (base : Word) (key : Format) : Word :=
  assemble (fun bit =>
    if legal : bit < 64 then base.getLsbD bit && (f ⟨bit, legal⟩ == key) else false) 64

theorem packedMasks_match (f : Fin 64 → Format) (pick : LowestBit) (base : Word) :
    let actual := sourceScan f pick ⟨base, base, 0⟩
    actual.runtime = expectedMask f base .unknown ∧ actual.known = expectedMask f base .sig := by
  dsimp only
  constructor <;> apply BitVec.eq_of_getLsbD_eq <;> intro bit legal
  · have mask := packedFormatMasks f pick base ⟨bit, legal⟩
    unfold expectedMask
    rw [assemble_bit _ _ _ legal]
    simpa only [dif_pos legal] using mask.1
  · have mask := packedFormatMasks f pick base ⟨bit, legal⟩
    unfold expectedMask
    rw [assemble_bit _ _ _ legal]
    simpa only [dif_pos legal] using mask.2

end IA64XmaPublication
