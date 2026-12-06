/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Suppression IA64BankExchange

private theorem setterChoosesBank (old value : BitVec 64) (inFlight deferred : Bool) :
    (cSetPsr ⟨old, 0, inFlight, deferred⟩ value).2.1 =
      (old.getLsbD 44 != value.getLsbD 44) := by
  simp only [cSetPsr]
  bv_decide

private theorem handlerBankZero (psr dcr : BitVec 64) :
    (SDM.interruptionPsr psr dcr).getLsbD 44 = false := by
  simp only [SDM.interruptionPsr]
  bv_decide

theorem sourceHandlerChoosesBank (before : Before) :
    (cSetPsr ⟨before.psr, 0, before.icInFlight, false⟩
      (cHandlerPsr before.psr before.dcr)).2.1 = before.psr.getLsbD 44 := by
  rw [setterChoosesBank, handlerPsr_matches, handlerBankZero]
  cases before.psr.getLsbD 44 <;> decide

structure BankObservation where
  liveValue : Word
  inactiveValue : Word
  liveNat : Word
  inactiveNat : BitVec 16

def cBankOnEntry (before : Before) (live inactive : Fin 16 → Word) (index : Fin 16)
    (liveTags : Word) (inactiveTags : BitVec 16) : BankObservation :=
  if (cSetPsr ⟨before.psr, 0, before.icInFlight, false⟩
        (cHandlerPsr before.psr before.dcr)).2.1 then
    ⟨cLiveGr live inactive index, cInactiveGr live inactive index,
      cLiveNat liveTags inactiveTags, cInactiveNat liveTags inactiveTags⟩
  else ⟨live index, inactive index, liveTags, inactiveTags⟩

def sdmBankOnEntry (before : Before) (live inactive : Fin 16 → Word) (index : Fin 16)
    (liveTags : Word) (inactiveTags : BitVec 16) : BankObservation :=
  if before.psr.getLsbD 44 then
    ⟨inactive index, live index, exchangeLiveNat liveTags inactiveTags, exchangeInactiveNat liveTags⟩
  else ⟨live index, inactive index, liveTags, inactiveTags⟩

theorem interruptionBanksMatch (before : Before) (live inactive : Fin 16 → Word)
    (index : Fin 16) (liveTags : Word) (inactiveTags : BitVec 16) :
    cBankOnEntry before live inactive index liveTags inactiveTags =
      sdmBankOnEntry before live inactive index liveTags inactiveTags := by
  simp only [cBankOnEntry, sdmBankOnEntry, sourceHandlerChoosesBank,
    liveGr, inactiveGr, IA64BankExchange.liveNat, IA64BankExchange.inactiveNat]

end IA64ExceptionEntry
