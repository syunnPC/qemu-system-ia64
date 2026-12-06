/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.IA32Logic

def completionDebug (psr : BitVec 64) (flags breakpoints : BitVec 32) : BitVec 32 :=
  let step := psr.getLsbD 40 || flags.getLsbD 8
  let data := breakpoints.extractLsb' 0 4
  if step || data != 0 then
    0#23 ++ 1#1 ++ data ++ (if step then 1#1 else 0#1) ++ 0#3
  else 0

theorem completeDebug_matches (psr : BitVec 64) (flags breakpoints : BitVec 32) :
    cCompleteDebug psr flags breakpoints = completionDebug psr flags breakpoints := by
  dsimp only [cCompleteDebug, completionDebug]
  bv_decide

theorem completeEflags_matches (raw : BitVec 32) :
    cCompleteEflags raw = raw.extractLsb' 17 15 ++ 0#1 ++ raw.extractLsb' 0 16 := by
  dsimp only [cCompleteEflags]
  bv_decide

theorem completePsr_matches (psr : BitVec 64) (hflags : BitVec 32) :
    cCompletePsr psr hflags =
      psr.extractLsb' 38 26 ++ 0#1 ++ psr.extractLsb' 34 3 ++
        hflags.extractLsb' 0 2 ++ psr.extractLsb' 0 32 := by
  dsimp only [cCompletePsr]
  bv_decide

theorem completeBreakpoints_matches : cCompleteBreakpointState = 0 := by
  decide

theorem completeIP_matches (base nextEip : BitVec 64) :
    cCompleteIP base nextEip = base.setWidth 32 + nextEip.setWidth 32 := by
  dsimp only [cCompleteIP]
  bv_decide

#print axioms completeDebug_matches
#print axioms completeEflags_matches
#print axioms completePsr_matches
#print axioms completeBreakpoints_matches
#print axioms completeIP_matches

theorem exceptionIsr_matches (vector code : BitVec 32) (ia32Exception trap : Bool) :
    cExceptionIsr vector code (if ia32Exception then 1 else 0) (if trap then 1 else 0) =
      (0#16 ++ vector ++ code.extractLsb' 0 16) |||
        (if ia32Exception && vector == 1 && !trap then 0x100000000 else 0) := by
  dsimp only [cExceptionIsr]
  bv_decide

theorem exceptionResume_matches (next_ip : BitVec 32) (base : BitVec 64) :
    cExceptionResume next_ip base = next_ip - base.setWidth 32 := by
  dsimp only [cExceptionResume]
  bv_decide

#print axioms exceptionIsr_matches
#print axioms exceptionResume_matches

def illegalCode (length : BitVec 5) (data32 address32 : Bool) (prefixBits : BitVec 3)
    (segment : BitVec 8) : BitVec 32 :=
  let saturated := if length > 15 then 15#4 else length.extractLsb' 0 4
  let role := if segment.msb then 0#9 else 0#1 ++ segment
  (saturated.setWidth 32 <<< 12) ||| (role.setWidth 32 <<< 7) |||
    (if segment.msb then 0 else 64) ||| (if prefixBits.getLsbD 2 then 8 else 0) |||
    (if prefixBits.getLsbD 0 then 16 else 0) ||| (if prefixBits.getLsbD 1 then 32 else 0) |||
    (if address32 then 4 else 0) ||| (if data32 then 2 else 0)

theorem illegalCode_matches (length : BitVec 5) (data32 address32 : Bool) (prefixBits : BitVec 3)
    (segment : BitVec 8) (valid : segment.msb = true ∨ segment < 6) :
    cIllegalCode length (if data32 then 1 else 0) (if address32 then 1 else 0) prefixBits segment =
      illegalCode length data32 address32 prefixBits segment := by
  dsimp only [cIllegalCode, illegalCode]
  bv_decide

def opcodeIim (bytes : BitVec 64) (length : BitVec 4) : BitVec 64 :=
  if length ≥ 8 then bytes else bytes &&& (((1 : BitVec 64) <<< (length.setWidth 64 <<< 3)) - 1)

theorem illegalIim_matches (bytes : BitVec 64) (length : BitVec 4) :
    cIllegalIim bytes length = opcodeIim bytes length := by
  dsimp only [cIllegalIim, opcodeIim]
  bv_decide

#print axioms illegalCode_matches
#print axioms illegalIim_matches

theorem absoluteEip_matches (pc base : BitVec 64) :
    cAbsoluteEip pc base = pc.setWidth 32 - base.setWidth 32 := by
  dsimp only [cAbsoluteEip]
  bv_decide

theorem relativeEip_matches (pc save current : BitVec 64) :
    (cRelativeEip pc save current).setWidth 32 =
      current.setWidth 32 + (pc.setWidth 32 - save.setWidth 32) := by
  dsimp only [cRelativeEip]
  bv_decide

theorem completionLinearIp_matches (pc base : BitVec 64) :
    cCompleteIP base ((cAbsoluteEip pc base).setWidth 64) = pc.setWidth 32 := by
  rw [completeIP_matches, absoluteEip_matches]
  bv_decide

#print axioms absoluteEip_matches
#print axioms relativeEip_matches
#print axioms completionLinearIp_matches

end IA64.IA32Logic
