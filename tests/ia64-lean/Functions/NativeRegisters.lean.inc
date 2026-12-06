/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace NativeRegisters

abbrev Word := BitVec 64
abbrev Predicates := Nat → Word

-- SDM Vol. 1 §§3.1.2, 3.1.4–3.1.5 and 4.5.1, and Vol. 3 mov br / mov pr.
-- QEMU stores the current logical predicate view as one word per register.
-- PR moves address the physical view without changing CFM.rrb.pr.
def bit (v : Word) (i : Nat) : Word := (v >>> i) &&& 1

theorem bit_eq (v : Word) (i : Nat) :
    bit v i = if v.getLsbD i then 1 else 0 := by
  apply BitVec.eq_of_getLsbD_eq
  intro j hj
  simp [bit, BitVec.getLsbD_and, BitVec.getLsbD_ushiftRight]
  split <;> simp_all
  all_goals cases j <;> simp_all

def rotlPr (v : Word) (s : Nat) : Word :=
  let v := v &&& 0xffffffffffff
  if s = 0 then v else ((v <<< s) ||| (v >>> (48 - s))) &&& 0xffffffffffff

def rotrPr (v : Word) (s : Nat) : Word :=
  let v := v &&& 0xffffffffffff
  if s = 0 then v else ((v >>> s) ||| (v <<< (48 - s))) &&& 0xffffffffffff

theorem rotateMask (i : Nat) : (0xffffffffffff : Word).getLsbD i = decide (i < 48) := by
  by_cases h : i < 64
  · let j : Fin 64 := ⟨i, h⟩
    change (0xffffffffffff : Word).getLsbD j.val = decide (j.val < 48)
    generalize j = j
    decide +revert
  · have h48 : ¬ i < 48 := by omega
    rw [BitVec.getLsbD_ge _ _ (by omega), decide_eq_false h48]

theorem inputBit (s : Nat) : (1 : Word).getLsbD s = decide (s = 0) := by
  cases s <;> simp

def inverseIndex (i s : Nat) := (i + 48 - s) % 48

theorem rotlPr_get (v : Word) (s i : Nat) (hs : s < 48) (hi : i < 48) :
    (rotlPr v s).getLsbD i = v.getLsbD (inverseIndex i s) := by
  simp only [rotlPr]
  split
  · rename_i h
    have eq : inverseIndex i s = i := by unfold inverseIndex; omega
    simp only [BitVec.getLsbD_and, rotateMask, eq, hi, decide_true, Bool.and_true]
  · rename_i h
    have iw : i < 64 := by omega
    simp only [BitVec.getLsbD_and, BitVec.getLsbD_or, BitVec.getLsbD_shiftLeft, BitVec.getLsbD_ushiftRight,
      rotateMask, decide_true, hi, Bool.and_true]
    by_cases le : s ≤ i
    · have eq : inverseIndex i s = i - s := by unfold inverseIndex; omega
      have hn : ¬ 48 - s + i < 48 := by omega
      have hp : i - s < 48 := by omega
      have hn' : ¬ i < s := by omega
      simp [eq, hn, hp, iw, hn']
    · have eq : inverseIndex i s = i + (48 - s) := by unfold inverseIndex; omega
      have hp : 48 - s + i < 48 := by omega
      have hl : i < s := by omega
      have hp' : i + (48 - s) < 48 := by omega
      simp [eq, hp, hp', iw, hl, Nat.add_comm]

theorem rotrPr_get (v : Word) (s i : Nat) (hs : s < 48) (hi : i < 48) :
    (rotrPr v s).getLsbD i = v.getLsbD ((i + s) % 48) := by
  simp only [rotrPr]
  split
  · rename_i h
    rw [h, Nat.add_zero, Nat.mod_eq_of_lt hi, BitVec.getLsbD_and, rotateMask, decide_eq_true hi, Bool.and_true]
  · rename_i h
    have iw : i < 64 := by omega
    simp only [BitVec.getLsbD_and, BitVec.getLsbD_or, BitVec.getLsbD_shiftLeft, BitVec.getLsbD_ushiftRight,
      rotateMask, decide_true, hi, Bool.and_true]
    by_cases le : s + i < 48
    · have hn : ¬ 48 - s ≤ i := by omega
      have hl : i < 48 - s := by omega
      simp [le, hl, iw, Nat.mod_eq_of_lt, Nat.add_comm]
    · have hp : 48 - s ≤ i := by omega
      have hn : i - (48 - s) < 48 := by omega
      have eq : (i + s) % 48 = i - (48 - s) := by omega
      have hl : ¬ i < 48 - s := by omega
      simp [le, hl, hn, iw, eq]

def packN (pr : Predicates) (base : Nat) : Nat → Word
  | 0 => 0
  | n + 1 => packN pr base n ||| (((pr (base + n)) &&& 1) <<< n)

theorem packN_get (pr : Predicates) (base n i : Nat) (hi : i < 64) :
    (packN pr base n).getLsbD i = (decide (i < n) && (pr (base + i)).getLsbD 0) := by
  induction n with
  | zero => simp [packN]
  | succ n ih =>
    simp only [packN, BitVec.getLsbD_or, ih, BitVec.getLsbD_shiftLeft, BitVec.getLsbD_and,
      inputBit, hi, decide_true, Bool.true_and]
    rcases Nat.lt_trichotomy i n with lt | eq | gt
    · have hl : i < n + 1 := by omega
      simp [lt, hl]
    · subst i
      simp
    · have hn : ¬ i < n := by omega
      have hnext : ¬ i < n + 1 := by omega
      have hsub : i - n ≠ 0 := by omega
      simp [hn, hnext, hsub]

def packBytes (pr : Predicates) (base : Nat) : Nat → Word
  | 0 => 0
  | n + 1 => packBytes pr base n ||| ((packN pr (base + 8 * n) 8) <<< (8 * n))

theorem packBytes_get (pr : Predicates) (base n i : Nat) (hi : i < 64) :
    (packBytes pr base n).getLsbD i = (decide (i < 8 * n) && (pr (base + i)).getLsbD 0) := by
  induction n with
  | zero => simp [packBytes]
  | succ n ih =>
    have hs : i - 8 * n < 64 := by omega
    simp only [packBytes, BitVec.getLsbD_or, ih, BitVec.getLsbD_shiftLeft, packN_get _ _ _ _ hs,
      hi, decide_true, Bool.true_and]
    by_cases h : i < 8 * n
    · have hnext : i < 8 * (n + 1) := by omega
      simp [h, hnext]
    · have hi' : base + 8 * n + (i - 8 * n) = base + i := by omega
      have hnext : (i - 8 * n < 8) = (i < 8 * (n + 1)) := by apply propext; constructor <;> intro <;> omega
      simp [h, hi', hnext]

def readPr (pr : Predicates) (rrb : Nat) : Word :=
  (packBytes pr 0 2 ||| (1 : Word)) ||| (rotlPr (packBytes pr 16 6) (rrb % 48) <<< 16)

def physToVirt (i rrb : Nat) : Nat :=
  if i < 16 then i else 16 + inverseIndex (i - 16) (rrb % 48)

theorem readPr_matches (pr : Predicates) (rrb i : Nat) (hi : i < 64) :
    (readPr pr rrb).getLsbD i =
      (decide (i = 0) || (pr (physToVirt i rrb)).getLsbD 0) := by
  simp only [readPr, BitVec.getLsbD_or, BitVec.getLsbD_shiftLeft,
    packBytes_get _ _ _ i hi, inputBit, hi, decide_true, Bool.true_and, Nat.zero_add]
  by_cases low : i < 16
  · simp only [physToVirt, low, if_pos, decide_true, Bool.true_and, Bool.not_true, Bool.false_and, Bool.or_false]
    exact Bool.or_comm _ _
  · have hs : rrb % 48 < 48 := Nat.mod_lt _ (by decide)
    have hp : i - 16 < 48 := by omega
    have hj : inverseIndex (i - 16) (rrb % 48) < 48 := Nat.mod_lt _ (by decide)
    have hw : inverseIndex (i - 16) (rrb % 48) < 64 := by omega
    rw [rotlPr_get _ _ _ hs hp, packBytes_get _ _ _ _ hw]
    simp [physToVirt, low, show i ≠ 0 by omega, show inverseIndex (i - 16) (rrb % 48) < 8 * 6 from hj]


-- The semantic contract of ctz64 on the nonzero inputs in both sparse loops.
def lowBit (mask k : BitVec 64) : Prop :=
  k < 64 ∧ ((mask >>> k) &&& 1) = 1 ∧ (mask &&& (((1 : Word) <<< k) - 1)) = 0

set_option maxRecDepth 4096 in
theorem clearLowBit_get (mask k i : BitVec 64) (least : lowBit mask k) :
    (((mask &&& (mask - 1)) >>> i) &&& 1) =
      if i = k then 0 else ((mask >>> i) &&& 1) := by
  unfold lowBit at least
  obtain ⟨bounded, set, lower⟩ := least
  bv_decide

def setPr (pr : Predicates) (i : Nat) (v : Word) : Predicates :=
  fun j => if j = i then v else pr j

-- Record the C loop's actual mask update at each iteration.
inductive SparseWrite (base : Nat) (v : Word) : Word → Predicates → Predicates → Prop where
  | done (pr : Predicates) : SparseWrite base v 0 pr pr
  | step (mask k : Word) (pr out : Predicates) (least : lowBit mask k)
      (rest : SparseWrite base v (mask &&& (mask - 1))
        (setPr pr (base + k.toNat) (bit v k.toNat)) out) : SparseWrite base v mask pr out

theorem bitShift (v i : Word) : ((v >>> i) &&& 1) = bit v i.toNat := rfl

theorem sparseWrite_matches (base : Nat) (v mask : Word) (pr out : Predicates)
    (trace : SparseWrite base v mask pr out) (i : Word) :
    out (base + i.toNat) =
      if ((mask >>> i) &&& 1) = 1 then bit v i.toNat else pr (base + i.toNat) := by
  induction trace with
  | done pr => simp
  | step mask k pr out least rest ih =>
    rw [ih, clearLowBit_get _ _ _ least]
    by_cases eq : i = k
    · subst i
      rw [least.2.1]
      simp [setPr]
    · have h : i.toNat ≠ k.toNat := fun heq => eq (BitVec.eq_of_toNat_eq heq)
      simp [setPr, eq, h]


theorem sparseWrite_below (base : Nat) (v mask : Word) (pr out : Predicates)
    (trace : SparseWrite base v mask pr out) (i : Nat) (below : i < base) :
    out i = pr i := by
  induction trace with
  | done pr => rfl
  | step mask k pr out least rest ih =>
    rw [ih]
    simp [setPr, show i ≠ base + k.toNat by omega]

theorem sparseWrite_nat (base : Nat) (v mask : Word) (pr out : Predicates)
    (trace : SparseWrite base v mask pr out) (i : Nat) (hi : i < 64) :
    out (base + i) = if mask.getLsbD i then bit v i else pr (base + i) := by
  have fit : i < 2 ^ 64 := by omega
  have step := sparseWrite_matches _ _ _ _ _ trace (BitVec.ofNatLT i fit)
  rw [bitShift, bit_eq] at step
  simpa using step

def denseWrite (base len : Nat) (v : Word) (pr : Predicates) : Predicates :=
  fun i => if base ≤ i ∧ i < base + len then bit v (i - base) else pr i

-- The bulk-copy path writes every entry in its chunk. The model permits the
-- sparse path for a full mask as well since its result agrees after fixing p0.
inductive ChunkWrite (base len : Nat) (v mask : Word) : Predicates → Predicates → Prop where
  | dense (full : Word) (pr : Predicates) :
      mask = full → (∀ i : Nat, full.getLsbD i = decide (i < len ∧ (base = 0 → i ≠ 0))) →
      ChunkWrite base len v mask pr (denseWrite base len v pr)
  | sparse (pr out : Predicates) :
      SparseWrite base v mask pr out → ChunkWrite base len v mask pr out

theorem chunkWrite_below (base len : Nat) (v mask : Word) (pr out : Predicates)
    (trace : ChunkWrite base len v mask pr out) (i : Nat) (low : i < base) :
    out i = pr i := by
  cases trace with
  | dense full pr eq bits => simp [denseWrite, show ¬ base ≤ i by omega]
  | sparse pr out sparse => exact sparseWrite_below _ _ _ _ _ sparse _ low

theorem chunkWrite_matches (base len : Nat) (v mask : Word) (pr out : Predicates)
    (trace : ChunkWrite base len v mask pr out) (i : Nat) (hi : i < 64)
    (notP0 : base = 0 → i ≠ 0) :
    out (base + i) = if mask.getLsbD i then bit v i else pr (base + i) := by
  cases trace with
  | dense full pr eq bits =>
    have same : (i < len ∧ (base = 0 → i ≠ 0)) = (i < len) := by
      apply propext
      exact ⟨And.left, fun h => ⟨h, notP0⟩⟩
    simp [eq, bits, same, denseWrite, show base + i - base = i by omega]
  | sparse pr out sparse => exact sparseWrite_nat _ _ _ _ _ sparse _ hi

def staticMask (mask : Word) : Word := mask &&& 0xfffe

theorem staticMask_get (mask : Word) (i : Nat) :
    (staticMask mask).getLsbD i = (mask.getLsbD i && decide (0 < i ∧ i < 16)) := by
  have maskBits : (0xfffe : Word).getLsbD i = decide (0 < i ∧ i < 16) := by
    by_cases h : i < 64
    · let j : Fin 64 := ⟨i, h⟩
      change (0xfffe : Word).getLsbD j.val = decide (0 < j.val ∧ j.val < 16)
      generalize j = j
      decide +revert
    · rw [BitVec.getLsbD_ge _ _ (by omega), decide_eq_false (by omega)]
  simp only [staticMask, BitVec.getLsbD_and, maskBits]

def physicalIndex (i rrb : Nat) : Nat :=
  if i < 16 then i else 16 + ((i - 16 + rrb % 48) % 48)

def writePrView (v mask : Word) (rrb : Nat) (pr : Predicates) : Predicates :=
  fun i => if i = 0 then 1
    else if mask.getLsbD (physicalIndex i rrb) then bit v (physicalIndex i rrb) else pr i

theorem writePr_matches (v mask : Word) (rrb : Nat) (pr st out : Predicates)
    (stat : ChunkWrite 0 16 v (staticMask mask) pr st)
    (rot : ChunkWrite 16 48 (rotrPr (v >>> 16) (rrb % 48))
      (rotrPr (mask >>> 16) (rrb % 48)) st out)
    (i : Nat) (hi : i < 64) :
    setPr out 0 1 i = writePrView v mask rrb pr i := by
  by_cases zero : i = 0
  · simp [zero, setPr, writePrView]
  simp only [setPr, zero, if_false, writePrView]
  by_cases low : i < 16
  · rw [chunkWrite_below _ _ _ _ _ _ rot _ low]
    have proj := chunkWrite_matches _ _ _ _ _ _ stat i hi (fun _ => zero)
    simpa [physicalIndex, low, staticMask_get, show 0 < i by omega] using proj
  · let j := i - 16
    have eq : i = 16 + j := by omega
    have hj : j < 48 := by omega
    have hw : j < 64 := by omega
    have hs : rrb % 48 < 48 := Nat.mod_lt _ (by decide)
    have effect := chunkWrite_matches _ _ _ _ _ _ rot j hw (by simp)
    rw [rotrPr_get _ _ _ hs hj, BitVec.getLsbD_ushiftRight] at effect
    rw [bit_eq, rotrPr_get _ _ _ hs hj, BitVec.getLsbD_ushiftRight, ← bit_eq] at effect
    have stays := chunkWrite_matches _ _ _ _ _ _ stat i hi (fun _ => zero)
    have unchanged : st i = pr i := by
      simpa [staticMask_get, low] using stays
    rw [← eq, unchanged] at effect
    simpa [physicalIndex, low, j] using effect

def rebaseDistance (old new : Nat) : Nat :=
  if old ≤ new then new - old else new + 48 - old

-- Source copy cases over the rotating suffix. memmove reads a snapshot.
def rebaseCopyIndex (shift i : Nat) : Nat :=
  if shift = 0 then i
  else if shift = 1 then (if i = 47 then 0 else i + 1)
  else if shift = 47 then (if i = 0 then 47 else i - 1)
  else if i < 48 - shift then i + shift else i - (48 - shift)

def rebasePr (pr : Predicates) (old new : Nat) : Predicates :=
  let s := rebaseDistance (old % 48) (new % 48)
  fun i =>
    if i = 0 ∧ s ≠ 0 then 1
    else if i < 16 then pr i
    else pr (16 + rebaseCopyIndex s (i - 16))

theorem rebaseCopyIndex_matches (shift i : Nat) (hs : shift < 48) (hi : i < 48) :
    rebaseCopyIndex shift i = (i + shift) % 48 := by
  unfold rebaseCopyIndex
  split
  · omega
  split
  · split <;> omega
  split
  · split <;> omega
  split <;> omega

theorem rebasePr_matches (pr : Predicates) (old new i : Nat) (hi : i < 64)
    (constant : pr 0 = 1) :
    rebasePr pr old new (physToVirt i new) = pr (physToVirt i old) := by
  by_cases low : i < 16
  · simp only [physToVirt, low, if_pos, rebasePr]
    split
    · rename_i h
      rw [h.1, constant]
    · rfl
  · have ho : old % 48 < 48 := Nat.mod_lt _ (by decide)
    have hn : new % 48 < 48 := Nat.mod_lt _ (by decide)
    let j := i - 16
    let v := inverseIndex j (new % 48)
    let d := rebaseDistance (old % 48) (new % 48)
    have jBound : j < 48 := by omega
    have vBound : v < 48 := Nat.mod_lt _ (by decide)
    have dBound : d < 48 := by
      dsimp [d, rebaseDistance]
      split <;> omega
    have target :
        (v + d) % 48 = inverseIndex j (old % 48) := by
      dsimp [v, d, rebaseDistance, inverseIndex]
      split <;> omega
    simp only [physToVirt, low, if_false, rebasePr]
    change (if (16 + v = 0 ∧ d ≠ 0) then 1 else
      if 16 + v < 16 then pr (16 + v) else pr (16 + rebaseCopyIndex d (16 + v - 16))) =
      pr (16 + inverseIndex j (old % 48))
    rw [if_neg (by omega), if_neg (by omega), show 16 + v - 16 = v by omega,
      rebaseCopyIndex_matches _ _ dBound vBound, target]

def loopRrb (raw : Nat) : Nat := if raw % 48 = 0 then 47 else raw % 48 - 1

def loopRotatePr (pr : Predicates) : Predicates :=
  fun i => if i = 0 then 1 else if i < 16 then pr i else if i = 16 then pr 63 else pr (i - 1)

theorem loopRotatePr_matches (pr : Predicates) (old i : Nat) (hi : i < 64) :
    loopRotatePr pr i = rebasePr pr old (loopRrb old) i ∧
      loopRrb old = (old + 47) % 48 := by
  have h : old % 48 < 48 := Nat.mod_lt _ (by decide)
  have next : loopRrb old = (old + 47) % 48 := by
    unfold loopRrb
    split <;> omega
  have move : rebaseDistance (old % 48) (loopRrb old % 48) = 47 := by
    rw [next, Nat.mod_mod]
    unfold rebaseDistance
    split <;> omega
  refine ⟨?_, next⟩
  unfold loopRotatePr rebasePr
  rw [move]
  by_cases zero : i = 0
  · simp [zero]
  by_cases low : i < 16
  · simp [zero, low]
  simp only [zero, false_and, if_false, low]
  rw [rebaseCopyIndex_matches _ _ (by decide) (by omega)]
  by_cases first : i = 16
  · subst i
    simp
  · rw [if_neg first]
    congr 1
    omega

def grSrc (gr : Nat → Word) (reg : Nat) : Word := if reg = 0 then 0 else gr reg

theorem grSrc_matches (gr : Nat → Word) (reg : Fin 128) :
    grSrc gr reg.val = (if reg.val = 0 then 0 else gr reg.val) := rfl

def cNatRead (nat : Nat → Word) (reg : Nat) : Bool := (nat (reg / 64)).getLsbD (reg % 64)

def cNatClear (nat : Nat → Word) (reg : Nat) : Nat → Word :=
  fun w => if w = reg / 64 then nat w &&& ~~~((1 : Word) <<< (reg % 64)) else nat w

theorem natClear_matches (nat : Nat → Word) (reg observe : Nat) :
    cNatRead (cNatClear nat reg) observe = (if observe = reg then false else cNatRead nat observe) := by
  have inWord : observe % 64 < 64 := Nat.mod_lt _ (by decide)
  have remainder : (¬ observe % 64 < reg % 64 ∧ observe % 64 - reg % 64 = 0) ↔
      observe % 64 = reg % 64 := by omega
  by_cases same : observe / 64 = reg / 64
  · have ident : (observe % 64 = reg % 64) ↔ observe = reg := by omega
    by_cases here : observe = reg
    · subst observe
      simp [cNatRead, cNatClear, inWord]
    · have different : observe % 64 ≠ reg % 64 := fun e => here (ident.mp e)
      simp only [cNatRead, cNatClear, same, if_pos, here, if_false, BitVec.getLsbD_and,
        BitVec.getLsbD_not, BitVec.getLsbD_shiftLeft, inputBit, inWord, decide_true, Bool.true_and]
      by_cases below : observe % 64 < reg % 64
      · simp [below]
      · have nzero : observe % 64 - reg % 64 ≠ 0 := fun e => different (remainder.mp ⟨below, e⟩)
        simp [below, nzero]
  · have here : observe ≠ reg := by omega
    simp [cNatRead, cNatClear, same, here]

-- Project the destination value and NaT tag. The stacked dirty bookkeeping,
-- issue-time validity checks and exception delivery are separate obligations.
def cWriteGr (gr : Nat → Word) (nat : Nat → Word) (knownClear : Bool)
    (reg : Nat) (v : Word) : (Nat → Word) × (Nat → Word) :=
  if reg = 0 then (gr, nat)
  else (setPr gr reg v, if knownClear then nat else cNatClear nat reg)

theorem grWrite_matches (gr nat : Nat → Word) (knownClear : Bool) (reg observe : Nat)
    (v : Word) (admitted : reg ≠ 0) (sound : knownClear = true → cNatRead nat reg = false) :
    (cWriteGr gr nat knownClear reg v).1 observe = (if observe = reg then v else gr observe) ∧
    cNatRead (cWriteGr gr nat knownClear reg v).2 observe =
      (if observe = reg then false else cNatRead nat observe) := by
  simp only [cWriteGr, admitted, if_false, setPr, true_and]
  cases knownClear
  · exact natClear_matches _ _ _
  · by_cases eq : observe = reg <;> simp [eq, sound]

def cBrIndex (b : Nat) : Nat := (BitVec.ofNat 64 b &&& (7 : BitVec 64)).toNat

theorem brIndex_matches (b : Fin 8) : cBrIndex b.val = b.val := by decide +revert

theorem moveFromBr_matches (br gr nat : Nat → Word) (knownClear : Bool)
    (b : Fin 8) (reg observe : Nat) (admitted : reg ≠ 0)
    (sound : knownClear = true → cNatRead nat reg = false) :
    (cWriteGr gr nat knownClear reg (br (cBrIndex b.val))).1 observe =
      (if observe = reg then br b.val else gr observe) ∧
    cNatRead (cWriteGr gr nat knownClear reg (br (cBrIndex b.val))).2 observe =
      (if observe = reg then false else cNatRead nat observe) := by
  rw [brIndex_matches]
  exact grWrite_matches _ _ _ _ _ _ admitted sound

def cNatCheck (nat : Nat → Word) (reg : Nat) (fact : Option Bool) : Bool :=
  match fact with
  | some b => b
  | none => cNatRead nat reg

def NatFactSound (nat : Nat → Word) (reg : Nat) (fact : Option Bool) : Prop :=
  (∀ known, fact = some known → known = (if reg = 0 then false else cNatRead nat reg)) ∧
    (reg = 0 → fact = some false)

theorem registerNatCheck_matches (nat : Nat → Word) (reg : Nat) (fact : Option Bool)
    (sound : NatFactSound nat reg fact) :
    cNatCheck nat reg fact = (if reg = 0 then false else cNatRead nat reg) := by
  obtain ⟨known, zero⟩ := sound
  cases eq : fact with
  | none =>
    have nzero : reg ≠ 0 := by
      intro h
      simp [eq] at zero
      exact zero h
    simp [cNatCheck, nzero]
  | some b => simpa [cNatCheck, eq] using known b eq

theorem moveToBr_matches (br gr nat : Nat → Word) (reg observe : Nat) (b : Fin 8)
    (fact : Option Bool) (sound : NatFactSound nat reg fact) :
    (if cNatCheck nat reg fact then none
      else some (setPr br (cBrIndex b.val) (grSrc gr reg) observe)) =
    (if reg ≠ 0 ∧ cNatRead nat reg then none
      else some (if observe = b.val then (if reg = 0 then 0 else gr reg) else br observe)) := by
  rw [registerNatCheck_matches _ _ _ sound]
  by_cases h : reg = 0 <;> simp [h, brIndex_matches, setPr, grSrc]

theorem moveFromPr_matches (pr : Predicates) (rrb : Nat) (gr nat : Nat → Word)
    (knownClear : Bool) (reg observe : Nat) (admitted : reg ≠ 0)
    (sound : knownClear = true → cNatRead nat reg = false) :
    (∀ i : Nat, i < 64 →
      ((cWriteGr gr nat knownClear reg (readPr pr rrb)).1 reg).getLsbD i =
        (decide (i = 0) || (pr (physToVirt i rrb)).getLsbD 0)) ∧
    cNatRead (cWriteGr gr nat knownClear reg (readPr pr rrb)).2 observe =
      (if observe = reg then false else cNatRead nat observe) := by
  refine ⟨?_, (grWrite_matches _ _ _ _ _ _ admitted sound).2⟩
  intro i hi
  rw [(grWrite_matches _ _ _ _ _ _ admitted sound).1, if_pos rfl]
  exact readPr_matches _ _ _ hi

theorem staticFastWrite_matches (v mask : Word) (pr out : Predicates)
    (trace : SparseWrite 0 v (mask &&& ~~~(1 : Word)) pr out)
    (static : ∀ i, 16 ≤ i → mask.getLsbD i = false)
    (rrb i : Nat) (hi : i < 64) :
    setPr out 0 1 i = writePrView v mask rrb pr i := by
  by_cases zero : i = 0
  · simp [zero, setPr, writePrView]
  simp only [setPr, zero, if_false, writePrView]
  have bitMask : (mask &&& ~~~(1 : Word)).getLsbD i = mask.getLsbD i := by
    simp only [BitVec.getLsbD_and, BitVec.getLsbD_not, inputBit, hi, zero,
      decide_true, decide_false, Bool.not_false, Bool.and_true, Bool.true_and]
  have track := sparseWrite_nat _ _ _ _ _ trace i hi
  simp only [Nat.zero_add, bitMask] at track
  rw [track]
  by_cases low : i < 16
  · simp [physicalIndex, low]
  · have phys : 16 ≤ physicalIndex i rrb := by simp [physicalIndex, low]
    simp [static _ (by omega : 16 ≤ i), static _ phys]

theorem lowerMask_get (k j : BitVec 64) (hk : k < 64) :
    (((((1 : BitVec 64) <<< k) - 1) >>> j) &&& 1) = if j < k then 1 else 0 := by
  bv_decide

theorem existsMinimum (p : Nat → Prop) (n : Nat) (witness : p n) :
    ∃ k, k ≤ n ∧ p k ∧ ∀ j, j < k → ¬ p j := by
  induction n using Nat.strongRecOn with
  | ind n ih =>
    by_cases prior : ∃ k, k < n ∧ p k
    · obtain ⟨k, lt, pred⟩ := prior
      obtain ⟨m, le, hm, lower⟩ := ih k lt pred
      exact ⟨m, by omega, hm, lower⟩
    · exact ⟨n, Nat.le_refl _, witness, fun j lt pred => prior ⟨j, lt, pred⟩⟩

theorem existsLowBit (mask : Word) (nonzero : mask ≠ 0) : ∃ k, lowBit mask k := by
  have found : ∃ j, j < 64 ∧ mask.getLsbD j = true := by
    apply Classical.byContradiction
    intro h
    apply nonzero
    apply BitVec.eq_of_getLsbD_eq
    intro i hi
    have none : ¬ mask.getLsbD i = true := fun set => h ⟨i, hi, set⟩
    simpa using none
  obtain ⟨j, hj, set⟩ := found
  obtain ⟨k, hk, setK, zeros⟩ := existsMinimum (fun i => mask.getLsbD i = true) j set
  let kb : BitVec 64 := BitVec.ofNatLT k (by omega)
  have bounded : kb < 64 := by
    change k < 64
    omega
  refine ⟨kb, bounded, ?_, ?_⟩
  · rw [bitShift, bit_eq]
    change (if mask.getLsbD k then (1 : Word) else 0) = 1
    simp [setK]
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  let ib : BitVec 64 := BitVec.ofNatLT i (by omega)
  have bits := lowerMask_get kb ib bounded
  rw [bitShift, bit_eq] at bits
  simp only [BitVec.getLsbD_and, BitVec.getLsbD_zero]
  by_cases below : i < k
  · have blank : mask.getLsbD i = false := by simpa using zeros i below
    simp [blank]
  · have above : ¬ ib < kb := below
    rw [if_neg above] at bits
    change (if (((1 : BitVec 64) <<< kb) - 1).getLsbD i then (1 : Word) else 0) = 0 at bits
    split at bits <;> simp_all

theorem clearLowBit_decreases (mask k : BitVec 64) (least : lowBit mask k) :
    mask &&& (mask - 1) < mask := by
  obtain ⟨bounded, set, lower⟩ := least
  bv_decide

theorem sparseWrite_total (base : Nat) (v : Word) (mask : Word) (pr : Predicates) :
    ∃ out, SparseWrite base v mask pr out := by
  generalize h : mask.toNat = n
  induction n using Nat.strongRecOn generalizing mask pr with
  | ind n ih =>
    by_cases zero : mask = 0
    · subst mask
      exact ⟨pr, SparseWrite.done pr⟩
    · obtain ⟨k, least⟩ := existsLowBit mask zero
      have dec := clearLowBit_decreases _ _ least
      rw [BitVec.lt_def, h] at dec
      obtain ⟨out, rest⟩ := ih _ dec _ _ rfl
      exact ⟨out, SparseWrite.step _ _ _ _ least rest⟩

theorem lowBit_unique (mask k j : BitVec 64) (h₁ : lowBit mask k) (h₂ : lowBit mask j) :
    k = j := by
  obtain ⟨bound₁, set₁, lower₁⟩ := h₁
  obtain ⟨bound₂, set₂, lower₂⟩ := h₂
  bv_decide

theorem chunkWrite_total (base len : Nat) (v mask full : Word) (pr : Predicates)
    (bits : ∀ i : Nat, full.getLsbD i = decide (i < len ∧ (base = 0 → i ≠ 0))) :
    ∃ out, ChunkWrite base len v mask pr out := by
  by_cases dense : mask = full
  · exact ⟨_, ChunkWrite.dense full pr dense bits⟩
  · obtain ⟨out, trace⟩ := sparseWrite_total base v mask pr
    exact ⟨out, ChunkWrite.sparse pr out trace⟩

def HelperWrite (v mask : Word) (rrb : Nat) (pr out : Predicates) : Prop :=
  ∃ st rotated,
    ChunkWrite 0 16 v (staticMask mask) pr st ∧
    ChunkWrite 16 48 (rotrPr (v >>> 16) (rrb % 48))
      (rotrPr (mask >>> 16) (rrb % 48)) st rotated ∧
    out = setPr rotated 0 1

theorem helperWrite_matches (v mask : Word) (rrb : Nat) (pr : Predicates) :
    (∃ out, HelperWrite v mask rrb pr out) ∧
    ∀ out, HelperWrite v mask rrb pr out →
      ∀ i : Nat, i < 64 → out i = writePrView v mask rrb pr i := by
  constructor
  · have lo : ∀ i : Nat, (0xfffe : Word).getLsbD i = decide (i < 16 ∧ (0 = 0 → i ≠ 0)) := by
      intro i
      have h := staticMask_get (BitVec.allOnes 64) i
      have eq : staticMask (BitVec.allOnes 64) = (0xfffe : Word) := by decide
      rw [eq] at h
      by_cases valid : i < 64
      · rw [h, BitVec.getLsbD_allOnes, decide_eq_true valid, Bool.true_and]
        by_cases zero : i = 0 <;> by_cases bound : i < 16 <;> simp_all <;> omega
      · rw [BitVec.getLsbD_ge _ _ (by omega), decide_eq_false (by omega)]
    have hi : ∀ i : Nat, (0xffffffffffff : Word).getLsbD i = decide (i < 48 ∧ (16 = 0 → i ≠ 0)) := by
      intro i
      rw [rotateMask]
      simp
    obtain ⟨st, hst⟩ := chunkWrite_total 0 16 v (staticMask mask) _ pr lo
    obtain ⟨rotated, hrot⟩ := chunkWrite_total 16 48 (rotrPr (v >>> 16) (rrb % 48))
      (rotrPr (mask >>> 16) (rrb % 48)) _ st hi
    exact ⟨_, st, rotated, hst, hrot, rfl⟩
  · rintro out ⟨st, rotated, stat, rot, rfl⟩ i hi
    exact writePr_matches _ _ _ _ _ _ stat rot i hi


def staticPrFastPath (mask : BitVec 64) : Bool :=
  let targets := mask &&& ~~~1
  (targets &&& ~~~0xffff) == 0 && (List.range 64).countP targets.getLsbD ≤ 4

theorem staticPrFastPath_isStatic (mask : BitVec 64)
    (fast : staticPrFastPath mask = true) :
    ∀ i, 16 ≤ i → mask.getLsbD i = false := by
  have guard : ((mask &&& ~~~1) &&& ~~~0xffff) = 0 := by
    exact beq_iff_eq.mp (Bool.and_eq_true_iff.mp fast).1
  intro i hi
  by_cases width : i < 64
  · have m16 : (0xffff : BitVec 64).getLsbD i = false := by
      let j : Fin 64 := ⟨i, width⟩
      have compare : (0xffff : BitVec 64).getLsbD j.val = decide (j.val < 16) := by
        generalize j = j
        decide +revert
      simpa [j, show ¬ i < 16 by omega] using compare
    have bits := congrArg (fun word : Word => word.getLsbD i) guard
    change (((mask &&& ~~~1) &&& ~~~0xffff).getLsbD i) = (0 : Word).getLsbD i at bits
    have zeroWord : (0 : Word).getLsbD i = false := by simp
    rw [zeroWord] at bits
    simpa only [BitVec.getLsbD_zero, BitVec.getLsbD_and, BitVec.getLsbD_not, width,
      decide_true, Bool.true_and, inputBit, show i ≠ 0 by omega, decide_false, Bool.not_false,
      m16, Bool.and_true] using bits
  · exact BitVec.getLsbD_ge _ _ (by omega)

-- The move runs after qualifying-predicate and issue checks. A none result
-- represents a Register NaT Consumption helper request before PR writeback.
def MoveToPr (gr nat : Nat → Word) (reg : Nat) (fact : Option Bool) (mask : Word)
    (rrb : Nat) (pr : Predicates) : Option Predicates → Prop :=
  fun out =>
    if cNatCheck nat reg fact then out = none
    else if staticPrFastPath mask then
      ∃ changed, SparseWrite 0 (grSrc gr reg) (mask &&& ~~~(1 : Word)) pr changed ∧
        out = some (setPr changed 0 1)
    else ∃ changed, HelperWrite (grSrc gr reg) mask rrb pr changed ∧ out = some changed

theorem moveToPr_matches (gr nat : Nat → Word) (reg : Nat) (fact : Option Bool)
    (sound : NatFactSound nat reg fact) (mask : Word) (rrb : Nat) (pr : Predicates) :
    (∃ out, MoveToPr gr nat reg fact mask rrb pr out) ∧
    ∀ out, MoveToPr gr nat reg fact mask rrb pr out →
      if reg ≠ 0 ∧ cNatRead nat reg then out = none
      else ∃ changed, out = some changed ∧ ∀ i : Nat, i < 64 →
        changed i = writePrView (if reg = 0 then 0 else gr reg) mask rrb pr i := by
  have check := registerNatCheck_matches _ _ _ sound
  have fault :
      cNatCheck nat reg fact = decide (reg ≠ 0 ∧ cNatRead nat reg = true) := by
    rw [check]
    by_cases zero : reg = 0 <;> simp [zero]
  simp only [MoveToPr, fault, decide_eq_true_eq]
  by_cases traps : reg ≠ 0 ∧ cNatRead nat reg = true
  · simp [traps]
  simp only [traps, if_false]
  by_cases fast : staticPrFastPath mask = true
  · obtain ⟨changed, trace⟩ := sparseWrite_total 0 (grSrc gr reg) (mask &&& ~~~(1 : Word)) pr
    refine ⟨⟨_, by simpa [fast] using Exists.intro changed (And.intro trace rfl)⟩, ?_⟩
    simp only [fast, if_true]
    rintro out ⟨regs, traced, eq⟩
    exact ⟨_, eq, fun i hi =>
      staticFastWrite_matches _ _ _ _ traced (staticPrFastPath_isStatic _ fast) _ _ hi⟩
  · obtain ⟨⟨changed, trace⟩, refineTrace⟩ := helperWrite_matches (grSrc gr reg) mask rrb pr
    refine ⟨⟨_, by simpa [fast] using Exists.intro changed (And.intro trace rfl)⟩, ?_⟩
    simp only [fast, if_false]
    rintro out ⟨regs, traced, eq⟩
    exact ⟨_, eq, refineTrace regs traced⟩

def rotatingWriteMask : Word := 0xffffffffffff0000

theorem movePrRot_matches (immediate : Word) (rrb : Nat) (pr : Predicates) :
    (∃ out, HelperWrite immediate rotatingWriteMask rrb pr out) ∧
    ∀ out, HelperWrite immediate rotatingWriteMask rrb pr out → ∀ i : Nat, i < 64 →
      out i = if i = 0 then 1
        else if i < 16 then pr i else bit immediate (physicalIndex i rrb) := by
  obtain ⟨total, refines⟩ := helperWrite_matches immediate rotatingWriteMask rrb pr
  refine ⟨total, ?_⟩
  intro out trace i hi
  rw [refines out trace i hi]
  have bits (n : Nat) (h : n < 64) : rotatingWriteMask.getLsbD n = decide (16 ≤ n) := by
    let j : Fin 64 := ⟨n, h⟩
    change rotatingWriteMask.getLsbD j.val = decide (16 ≤ j.val)
    generalize j = j
    decide +revert
  by_cases zero : i = 0
  · simp [zero, writePrView]
  by_cases low : i < 16
  · have clear : rotatingWriteMask.getLsbD i = false := by
      rw [bits i hi, decide_eq_false (by omega)]
    simp [writePrView, zero, physicalIndex, low, clear]
  · have h := Nat.mod_lt (i - 16 + rrb % 48) (by decide : 0 < 48)
    have set : rotatingWriteMask.getLsbD (physicalIndex i rrb) = true := by
      rw [bits _ (by simp [physicalIndex, low]; omega), decide_eq_true (by simp [physicalIndex, low])]
    simp [writePrView, zero, low, set]

-- An ordinary masked PR move uses one mask bit for the entire rotating
-- region. The CFM rotation changes membership only inside that region.
def uniformRotatingMask (mask : Word) : Prop :=
  ∀ i : Nat, 16 ≤ i → i < 64 → mask.getLsbD i = mask.getLsbD 16

def predicateFactsSound (zero one : Word) (pr : Predicates) : Prop :=
  ∀ i : Nat, i < 64 →
    (zero.getLsbD i = true → pr i = 0) ∧ (one.getLsbD i = true → pr i = 1)

def cInvalidatePr (known mask : Word) : Word := known &&& ~~~(mask &&& ~~~(1 : Word))

theorem retainedPrFact (known mask : Word) (i : Nat) (hi : i < 64)
    (retained : (cInvalidatePr known mask).getLsbD i = true) :
    known.getLsbD i = true ∧ (i = 0 ∨ mask.getLsbD i = false) := by
  simp only [cInvalidatePr, BitVec.getLsbD_and, BitVec.getLsbD_not, inputBit, hi,
    decide_true, Bool.true_and, Bool.and_eq_true, Bool.not_eq_true', Bool.and_eq_false_iff] at retained
  exact ⟨retained.1, retained.2.elim Or.inr (fun h => Or.inl (by simpa using h))⟩

theorem retainedPr_mapped (mask : Word) (uniform : uniformRotatingMask mask)
    (rrb i : Nat) (hi : i < 64) (clear : mask.getLsbD i = false) :
    mask.getLsbD (physicalIndex i rrb) = false := by
  by_cases low : i < 16
  · simpa [physicalIndex, low] using clear
  · have bound : (i - 16 + rrb % 48) % 48 < 48 := Nat.mod_lt _ (by decide)
    simp only [physicalIndex, low, if_false]
    rw [uniform _ (by omega) (by omega), ← uniform i (by omega) hi, clear]

theorem invalidationPreservesPrFacts (pr : Predicates) (v mask zero one : Word)
    (rrb : Nat) (exec knownFalse : Bool)
    (sound : predicateFactsSound zero one pr) (fixed : pr 0 = 1)
    (uniform : uniformRotatingMask mask) (skip : knownFalse = true → exec = false) :
    predicateFactsSound
      (if knownFalse then zero else cInvalidatePr zero mask)
      (if knownFalse then one else cInvalidatePr one mask)
      (if exec then writePrView v mask rrb pr else pr) := by
  by_cases bypass : knownFalse = true
  · simpa [bypass, skip bypass] using sound
  simp only [bypass, if_false]
  intro i hi
  have retained (known : Word) (bitKnown : (cInvalidatePr known mask).getLsbD i = true) :
      (if exec then writePrView v mask rrb pr else pr) i = pr i ∧ known.getLsbD i = true := by
    obtain ⟨wasKnown, zeroOrClear⟩ := retainedPrFact _ _ _ hi bitKnown
    constructor
    · cases exec
      · rfl
      · rcases zeroOrClear with zero | clear
        · simp [zero, writePrView, fixed]
        · by_cases zero : i = 0
          · simp [zero, writePrView, fixed]
          · simp [zero, writePrView, retainedPr_mapped mask uniform rrb i hi clear]
    · exact wasKnown
  constructor
  · intro keeps
    obtain ⟨unchanged, old⟩ := retained zero keeps
    exact unchanged.trans ((sound i hi).1 old)
  · intro keeps
    obtain ⟨unchanged, old⟩ := retained one keeps
    exact unchanged.trans ((sound i hi).2 old)

def prMask17 (raw : BitVec 41) : Word :=
  (raw.extractLsb' 36 1 ++ raw.extractLsb' 24 8 ++ raw.extractLsb' 6 7 ++ 0#1).signExtend 64

def decodedPrMask (raw : BitVec 41) : Word :=
  let slot : BitVec 64 := raw.zeroExtend 64
  let field := (((slot >>> 6) &&& 0x7f) <<< 1) |||
    (((slot >>> 24) &&& 0xff) <<< 8) ||| (((slot >>> 36) &&& 1) <<< 16)
  ((((field &&& 0x1ffff) ^^^ 0x10000) - 0x10000) &&& ~~~1)

theorem decodedPrMask_matches (raw : BitVec 41) : decodedPrMask raw = prMask17 raw := by
  unfold decodedPrMask prMask17
  bv_decide

theorem prMask17_uniform (raw : BitVec 41) : uniformRotatingMask (prMask17 raw) := by
  intro i lo hi
  rcases Nat.eq_or_lt_of_le lo with same | high
  · rw [← same]
  · simp only [prMask17, BitVec.getLsbD_signExtend]
    rw [if_neg (show ¬ i < 17 by omega)]
    simp only [hi, decide_true, Bool.true_and]
    rfl

theorem rotateMask_uniform : uniformRotatingMask rotatingWriteMask := by
  intro i lo hi
  let j : Fin 64 := ⟨i, hi⟩
  have eq : rotatingWriteMask.getLsbD j.val = decide (16 ≤ j.val) := by
    generalize j = n
    decide +revert
  change rotatingWriteMask.getLsbD i = decide (16 ≤ i) at eq
  rw [eq, decide_eq_true lo]
  decide


inductive PredicateMoveMask where
  | masked (raw : BitVec 41)
  | rotating

def PredicateMoveMask.word : PredicateMoveMask → Word
  | .masked raw => decodedPrMask raw
  | .rotating => rotatingWriteMask

theorem predicateMoveFacts_matches (form : PredicateMoveMask) (pr : Predicates)
    (value zero one : Word) (rrb : Nat) (exec knownFalse : Bool)
    (sound : predicateFactsSound zero one pr) (fixed : pr 0 = 1)
    (skip : knownFalse = true → exec = false) :
    predicateFactsSound
      (if knownFalse then zero else cInvalidatePr zero form.word)
      (if knownFalse then one else cInvalidatePr one form.word)
      (if exec then writePrView value form.word rrb pr else pr) := by
  apply invalidationPreservesPrFacts _ _ _ _ _ _ _ _ sound fixed _ skip
  cases form with
  | masked raw => simpa [PredicateMoveMask.word, decodedPrMask_matches] using prMask17_uniform raw
  | rotating => exact rotateMask_uniform

end NativeRegisters
