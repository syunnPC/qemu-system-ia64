/- SPDX-License-Identifier: GPL-2.0-or-later -/

def publishedM50 (raw : BitVec 41) : Bool :=
  raw.extractLsb' 37 4 == 0 && raw.extractLsb' 33 3 == 0 &&
  raw.extractLsb' 27 6 == 1 && raw.getLsbD 26 && raw.extractLsb' 10 2 == 1

def publishedM43Dahr (raw : BitVec 41) : Bool :=
  raw.extractLsb' 37 4 == 1 && raw.extractLsb' 27 9 == 0x20

theorem m50MatchesOldModelNoopPath (raw : BitVec 41) (address : BitVec 64) (slot : BitVec 8) :
    (cM50HintNoop raw address slot).getLsbD 0 = publishedM50 raw := by
  dsimp only [cM50HintNoop, publishedM50]
  bv_decide

theorem m43DahrMatchesOldModelConditionalFaultPath
    (raw : BitVec 41) (address : BitVec 64) (slot : BitVec 8) :
    (cM43ConditionalIllegal raw address slot).getLsbD 0 = publishedM43Dahr raw := by
  dsimp only [cM43ConditionalIllegal, publishedM43Dahr]
  bv_decide

#print axioms m50MatchesOldModelNoopPath
#print axioms m43DahrMatchesOldModelConditionalFaultPath
