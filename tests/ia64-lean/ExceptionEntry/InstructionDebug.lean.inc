/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

set_option maxRecDepth 4096
set_option maxHeartbeats 1000000

namespace SDM

-- Vol. 2 §7.1.1, Table 7-1. The upper address byte always participates,
-- and a bundle comparison ignores the low four address bits.
def debugPrivilege (psr control : BitVec 64) : Bool :=
  let cpl := psr.extractLsb' 32 2
  if cpl == 0 then control.getLsbD 56 else
  if cpl == 1 then control.getLsbD 57 else
  if cpl == 2 then control.getLsbD 58 else control.getLsbD 59

def ibrPair (address breakpoint control psr : BitVec 64) : Bool :=
  control.getLsbD 63 && debugPrivilege psr control &&
  (address.extractLsb' 56 8 == breakpoint.extractLsb' 56 8) &&
  (((address ^^^ breakpoint).extractLsb' 4 52 &&& control.extractLsb' 4 52) == 0)

def ibrMatch (address psr : Word) (breakpoints : Breakpoints) : Bool :=
  ([0, 1, 2, 3] : List (Fin 4)).any fun i =>
    ibrPair address (breakpoints i).1 (breakpoints i).2 psr

-- §7.1.1 reports the debug fault before instruction execution, even
-- when the qualifying predicate is false.
def instructionDebugGate (address psr : Word) (breakpoints : Breakpoints) : Bool :=
  (psr.getLsbD 24 && !psr.getLsbD 37) && ibrMatch address psr breakpoints

-- Vol. 2 §8.3 Debug vector. The mask selects the execution bit in ISR,
-- and CR.IFA is observed when interruption collection is enabled.
def instructionDebugEntry (before : Before) (fault : Fault) : Observation × Option Word :=
  let collect := collecting before.psr
  (⟨before.iva + 0x5900, interruptionPsr before.psr before.dcr,
     illegalIsr (fault.slot.setWidth 2) (!collect || before.icInFlight) ||| (1#64 <<< 32#64),
     if before.icInFlight then none else some (savedState before fault), false, true⟩,
   if collect then some fault.bundle else none)

end SDM

theorem ibrPairCount : cIbrPairCount = 4 := by decide

theorem ibrPairMatches (address breakpoint control psr : BitVec 64) :
    cIbrPair address breakpoint control psr = SDM.ibrPair address breakpoint control psr := by
  simp only [cIbrPair, SDM.ibrPair, SDM.debugPrivilege]
  bv_decide

theorem ibrMatches (address psr : Word) (breakpoints : Breakpoints) :
    cIbrMatch address psr breakpoints = SDM.ibrMatch address psr breakpoints := by
  simp [cIbrMatch, SDM.ibrMatch, ibrPairMatches, Bool.or_assoc]

theorem debugGateMatches (address psr : Word) (breakpoints : Breakpoints) :
    cDebugGate address psr breakpoints = SDM.instructionDebugGate address psr breakpoints := by
  rw [cDebugGate, SDM.instructionDebugGate, ibrMatches]
  have gates (psr : BitVec 64) :
      ((psr &&& (1#64 <<< 24#64) != 0) && (psr &&& (1#64 <<< 37#64) == 0)) =
        (psr.getLsbD 24 && !psr.getLsbD 37) := by bv_decide
  exact congrArg (fun ready => ready && SDM.ibrMatch address psr breakpoints) (gates psr)

def cInstructionDebug (before : Before) (fault : Fault) (breakpoints : Breakpoints) :
    Option (Observation × Option Word) :=
  if cDebugGate fault.bundle before.psr breakpoints then
    let prepared := { before with isr := cDebugCode }
    let pending := cRaiseWithCode cDebugNumber { fault with raw := 0 }
    some (cDebugVector prepared pending)
  else none

private theorem deliveredDebug (before : Before) (fault : Fault)
    (aligned : fault.bundle &&& 15 = 0) (ivaAligned : before.iva &&& 0x7fff = 0)
    (valid : fault.slot < 3) :
    cDebugVector { before with isr := cDebugCode }
      (cRaiseWithCode cDebugNumber { fault with raw := 0 }) =
      SDM.instructionDebugEntry before fault := by
  have vector : ((before.iva &&& 18446744073709518848#64) ||| 22784#64) =
      before.iva + 22784#64 := by
    generalize before.iva = iva at ivaAligned ⊢
    bv_decide
  have ifa : cDebugCollect before.psr = SDM.collecting before.psr := by
    unfold cDebugCollect SDM.collecting
    generalize before.psr = psr
    bv_decide
  simp only [cDebugVector, SDM.instructionDebugEntry, observe, raise_packet_with_code]
  rw [collect_matches, handlerPsr_matches, iip_matches _ aligned, ipsr_matches, ifa,
    isr_matches _ _ _ valid]
  simp [SDM.savedState, vector, cDebugCode, BitVec.or_comm]

theorem instructionDebugMatches (before : Before) (fault : Fault) (breakpoints : Breakpoints)
    (aligned : fault.bundle &&& 15 = 0) (ivaAligned : before.iva &&& 0x7fff = 0)
    (valid : fault.slot < 3) :
    cInstructionDebug before fault breakpoints =
      if SDM.instructionDebugGate fault.bundle before.psr breakpoints then
        some (SDM.instructionDebugEntry before fault)
      else none := by
  simp only [cInstructionDebug, debugGateMatches, deliveredDebug before fault aligned ivaAligned valid]

end IA64ExceptionEntry
