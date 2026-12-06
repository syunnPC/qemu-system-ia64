/- SPDX-License-Identifier: GPL-2.0-or-later -/

abbrev Word := BitVec 64

-- Vol. 2 §3.1, §3.2.1 and §5.5.1. Both banks own the sixteen
-- static registers r16–r31 and their corresponding NaT bits.
def exchangeLiveNat (liveNat : Word) (inactiveNat : BitVec 16) : Word :=
  liveNat.extractLsb' 32 32 ++ inactiveNat ++ liveNat.extractLsb' 0 16

def exchangeInactiveNat (liveNat : Word) : BitVec 16 := liveNat.extractLsb' 16 16

private theorem indices (index : Nat) (bound : index < 16) :
    index = 0 ∨ index = 1 ∨ index = 2 ∨ index = 3 ∨ index = 4 ∨ index = 5 ∨
    index = 6 ∨ index = 7 ∨ index = 8 ∨ index = 9 ∨ index = 10 ∨ index = 11 ∨
    index = 12 ∨ index = 13 ∨ index = 14 ∨ index = 15 := by omega

theorem liveGr (live inactive : Fin 16 → Word) (index : Fin 16) :
    cLiveGr live inactive index = inactive index := by
  rcases index with ⟨index, bound⟩
  rcases indices index bound with is | is | is | is | is | is | is | is |
    is | is | is | is | is | is | is | is <;> subst index <;> rfl

theorem inactiveGr (live inactive : Fin 16 → Word) (index : Fin 16) :
    cInactiveGr live inactive index = live index := by
  rcases index with ⟨index, bound⟩
  rcases indices index bound with is | is | is | is | is | is | is | is |
    is | is | is | is | is | is | is | is <;> subst index <;> rfl

theorem liveNat (live : Word) (inactive : BitVec 16) :
    cLiveNat live inactive = exchangeLiveNat live inactive := by
  simp only [cLiveNat, exchangeLiveNat] <;> bv_decide

theorem inactiveNat (live : Word) (inactive : BitVec 16) :
    cInactiveNat live inactive = exchangeInactiveNat live := by
  simp only [cInactiveNat, exchangeInactiveNat] <;> bv_decide

theorem bankExchange (live inactive : Fin 16 → Word) (index : Fin 16)
    (liveTags : Word) (inactiveTags : BitVec 16) :
    cLiveGr live inactive index = inactive index ∧
    cInactiveGr live inactive index = live index ∧
    cLiveNat liveTags inactiveTags = exchangeLiveNat liveTags inactiveTags ∧
    cInactiveNat liveTags inactiveTags = exchangeInactiveNat liveTags :=
  ⟨liveGr _ _ _, inactiveGr _ _ _, liveNat _ _, inactiveNat _ _⟩
