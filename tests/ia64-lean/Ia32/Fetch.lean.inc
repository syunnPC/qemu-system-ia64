/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

-- SDM Volume 1, Table 6-4 (code fetch columns).
def fetchAllowed (descriptor flags hflags : BitVec 32) (cr0 cr4 : BitVec 64)
    (within span : Bool) : Bool :=
  let cpl := hflags.extractLsb' 0 2
  let vm := flags.getLsbD 17
  let protectedMode := cr0.getLsbD 0
  let validDescriptor := descriptor.getLsbD 8 && descriptor.getLsbD 12 &&
    descriptor.getLsbD 15 && (descriptor.getLsbD 11 || !descriptor.getLsbD 10)
  let validMode := if vm then
    protectedMode && cpl == 3 && descriptor.extractLsb' 13 2 == 3 && !descriptor.getLsbD 22
    else protectedMode || cpl == 0
  let waiting := flags.getLsbD 19 && flags.getLsbD 20 && protectedMode && cpl == 3 &&
    (cr4.getLsbD 1 || (vm && cr4.getLsbD 0))
  validDescriptor && validMode && within && span && !waiting

theorem fetchAllowed_matches (descriptor flags hflags : BitVec 32) (cr0 cr4 : BitVec 64)
    (within span : Bool) :
    (cFetchAllowed descriptor flags hflags cr0 cr4 (if within then 1 else 0)
      (if span then 1 else 0)).getLsbD 0 = fetchAllowed descriptor flags hflags cr0 cr4 within span := by
  dsimp only [cFetchAllowed, fetchAllowed]
  bv_decide

def breakpointEnabled (psr address control : BitVec 64) : Bool :=
  let cpl := psr.extractLsb' 32 2
  let privilege := if cpl = 0 then control.getLsbD 56 else if cpl = 1 then control.getLsbD 57
    else if cpl = 2 then control.getLsbD 58 else control.getLsbD 59
  address.extractLsb' 32 32 == 0 && control.getLsbD 63 && privilege

def breakpointAddress (address control : BitVec 64) (ip : BitVec 32) : Bool :=
  let mask := control.extractLsb' 0 32
  (ip &&& mask) == (address.extractLsb' 0 32 &&& mask)

theorem fetchBreakEnabled_matches (psr address control : BitVec 64) :
    (cFetchBreakEnabled psr address control).getLsbD 0 = breakpointEnabled psr address control := by
  dsimp only [cFetchBreakEnabled, breakpointEnabled]
  bv_decide

theorem fetchBreakAddress_matches (address control : BitVec 64) (ip : BitVec 32) :
    (cFetchBreakLow address control ip).getLsbD 0 = breakpointAddress address control ip := by
  dsimp only [cFetchBreakLow, ia32_debug_address_match, breakpointAddress]
  bv_decide

def cFetchBreakPair (psr address control : BitVec 64) (ip : BitVec 32) : Bool :=
  (cFetchBreakEnabled psr address control).getLsbD 0 && (cFetchBreakLow address control ip).getLsbD 0

theorem fetchBreakPair_matches (psr address control : BitVec 64) (ip : BitVec 32) :
    cFetchBreakPair psr address control ip =
      (breakpointEnabled psr address control && breakpointAddress address control ip) := by
  simp only [cFetchBreakPair, fetchBreakEnabled_matches, fetchBreakAddress_matches]

def fetchFault (psr : BitVec 64) (flags : BitVec 32) (hit allowed : Bool) : BitVec 32 :=
  if psr.getLsbD 24 && !psr.getLsbD 37 && !flags.getLsbD 16 && hit then 1
  else if allowed then 0 else 13

theorem fetchFault_matches (psr : BitVec 64) (flags : BitVec 32) (hit allowed : Bool) :
    cFetchFault psr flags (if hit then 1 else 0) (if allowed then 1 else 0) =
      fetchFault psr flags hit allowed := by
  dsimp only [cFetchFault, fetchFault]
  bv_decide

#print axioms fetchAllowed_matches
#print axioms fetchBreakPair_matches
#print axioms fetchFault_matches

theorem fetchSecondPage_matches (linear : BitVec 32) :
    cFetchSecondPage linear = ((linear.extractLsb' 12 20) + 1) ++ 0#12 := by
  dsimp only [cFetchSecondPage]
  bv_decide

theorem fetchCrossing_matches (linear : BitVec 32) (size : BitVec 4) :
    (cFetchCrossesPage linear size).getLsbD 0 =
      decide (4096 < (linear.extractLsb' 0 12).setWidth 13 + size.setWidth 13) := by
  dsimp only [cFetchCrossesPage]
  bv_decide

-- SDM Volume 2 §5.6.1 Class A. An eligible second-page probe precedes the
-- code-fetch limit failure. At equality, the code-fetch fault comes first.
theorem fetchProbeGate_matches (crosses within beyond firstValid spanValid : Bool) :
    (cSecondPageProbeGate (if crosses then 1 else 0) (if within then 1 else 0)
      (if beyond then 1 else 0) (if firstValid then 1 else 0) (if spanValid then 1 else 0)).getLsbD 0 =
    (crosses && within && beyond && firstValid && spanValid) := by
  dsimp only [cSecondPageProbeGate]
  bv_decide

#print axioms fetchSecondPage_matches
#print axioms fetchCrossing_matches
#print axioms fetchProbeGate_matches

end IA64.IA32Logic
