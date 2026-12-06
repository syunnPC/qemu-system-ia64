/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Migration

def bigEndian (x : BitVec 64) : BitVec 64 :=
  x.extractLsb' 56 8 ++ x.extractLsb' 48 8 ++
  x.extractLsb' 40 8 ++ x.extractLsb' 32 8 ++
  x.extractLsb' 24 8 ++ x.extractLsb' 16 8 ++
  x.extractLsb' 8 8 ++ x.extractLsb' 0 8

theorem writerBigEndian (x : BitVec 64) : sourcePut x = bigEndian x := by
  unfold sourcePut bigEndian
  bv_decide

theorem readerAfterWriter (x : BitVec 64) : sourceGet (sourcePut x) = x := by
  unfold sourceGet sourcePut
  bv_decide

theorem registerElementsRoundTrip (registers : List (BitVec 64)) :
    (registers.map sourcePut).map sourceGet = registers := by
  induction registers with
  | nil => rfl
  | cons value values inductionHypothesis =>
    simp only [List.map_cons, readerAfterWriter, inductionHypothesis]

end IA64Migration
