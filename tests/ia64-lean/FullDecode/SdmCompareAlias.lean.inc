/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FullDecodeImplementation
open FullDecodeSpec
set_option maxRecDepth 16384
set_option maxHeartbeats 0

inductive ZeroRelation where
  | lt | le | gt | ge

inductive AliasUpdate where
  | andMode | orMode | orAndcm | andcm | orcm | andOrcm

def swapZeroRelation (rel : ZeroRelation) : ZeroRelation :=
  match rel with
  | .lt => .gt
  | .le => .ge
  | .gt => .lt
  | .ge => .le

def invertZeroRelation (rel : ZeroRelation) : ZeroRelation :=
  match rel with
  | .lt => .ge
  | .le => .gt
  | .gt => .le
  | .ge => .lt

def reversedPredicateUpdate (update : AliasUpdate) : Bool :=
  match update with
  | .andcm | .orcm | .andOrcm => true
  | _ => false

def exchangedTargets (update : AliasUpdate) : Bool :=
  match update with
  | .andOrcm => true
  | _ => false

def zeroMajor (update : AliasUpdate) : BitVec 4 :=
  match update with
  | .andMode | .andcm => 12
  | .orMode | .orcm => 13
  | _ => 14

def zeroRelationCode (rel : ZeroRelation) : BitVec 2 :=
  match rel with
  | .gt => 0
  | .le => 1
  | .ge => 2
  | .lt => 3

def zeroCanonicalRelation (rel : ZeroRelation) (update : AliasUpdate) : ZeroRelation :=
  let swapped := swapZeroRelation rel
  if reversedPredicateUpdate update then invertZeroRelation swapped else swapped

def zeroAliasWord (width : BitVec 1) (rel : ZeroRelation) (update : AliasUpdate)
    (qp p1 p2 : BitVec 6) (src : BitVec 7) : Slot :=
  let code := zeroRelationCode (zeroCanonicalRelation rel update)
  let (dst1, dst2) := swap (exchangedTargets update) p1 p2
  zeroMajor update ++ 1#1 ++ width.zeroExtend 2 ++ code.extractLsb' 1 1 ++
    dst2 ++ src ++ 0#7 ++ code.extractLsb' 0 1 ++ dst1 ++ qp

def zeroCanonicalForm (width : BitVec 1) (major : BitVec 4) (rel : ZeroRelation) : Form :=
  let code := zeroRelationCode rel
  .cmp .a7 major (width.zeroExtend 2) (code.extractLsb' 1 1) (some (code.extractLsb' 0 1))

def zeroRelation (rel : ZeroRelation) (a b : BitVec n) : Bool :=
  match rel with
  | .lt => a.slt b
  | .le => a.sle b
  | .gt => b.slt a
  | .ge => b.sle a

def zeroRelationOfWidth (width : BitVec 1) (rel : ZeroRelation) (a b : Word) : Bool :=
  if width = 0 then zeroRelation rel a b
  else zeroRelation rel (a.setWidth 32) (b.setWidth 32)

def predicateWrites (update : AliasUpdate) (result qualifies nat : Bool) :
    Option Bool × Option Bool :=
  if !qualifies then (none, none)
  else match update with
    | .andMode => if nat || !result then (some false, some false) else (none, none)
    | .orMode => if !nat && result then (some true, some true) else (none, none)
    | .orAndcm => if !nat && result then (some true, some false) else (none, none)
    | .andcm => if nat || result then (some false, some false) else (none, none)
    | .orcm => if !nat && !result then (some true, some true) else (none, none)
    | .andOrcm => if !nat && !result then (some false, some true) else (none, none)

def encodedUpdate (update : AliasUpdate) : AliasUpdate :=
  match update with
  | .andMode | .andcm => .andMode
  | .orMode | .orcm => .orMode
  | _ => .orAndcm

def sdmZeroAliasState (width : BitVec 1) (rel : ZeroRelation)
    (update : AliasUpdate) (value : Word) (qualifies nat : Bool) : Option Bool × Option Bool :=
  let result := zeroRelationOfWidth width (zeroCanonicalRelation rel update) 0 value
  let (p1, p2) := predicateWrites (encodedUpdate update) result qualifies nat
  swap (exchangedTargets update) p1 p2

def sdmZeroAliasLegal (low : Word) (index : BitVec 2) : Prop :=
  validTemplate (templateBits low) = true ∧ index < 3 ∧
    let unit := templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index
    unit = mUnit ∨ unit = iUnit

def SdmZeroCompareAliasContract (width : BitVec 1) (decode : BitVec 4 → ZeroRelation → FormDecoder) : Prop :=
  (∀ rel update low high address index qp p1 p2 src,
    sdmZeroAliasLegal low index →
    slotBits low high index = zeroAliasWord width rel update qp p1 p2 src →
    let unit := templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index
    let (dst1, dst2) := swap (exchangedTargets update) p1 p2
    decode (zeroMajor update) (zeroCanonicalRelation rel update) low high address index =
      compareRecord unit (zeroAliasWord width rel update qp p1 p2 src) address index qp dst1 dst2 0 src 0 0) ∧
  (∀ rel update value qualifies nat,
    sdmZeroAliasState width rel update value qualifies nat =
      predicateWrites update (zeroRelationOfWidth width rel value 0) qualifies nat)

private theorem zeroAliasesEncoded (width : BitVec 1) (rel : ZeroRelation) (update : AliasUpdate)
    (qp p1 p2 : BitVec 6) (src : BitVec 7) :
    aEncoding (zeroCanonicalForm width (zeroMajor update) (zeroCanonicalRelation rel update))
      (zeroAliasWord width rel update qp p1 p2 src) := by
  cases rel <;> cases update <;>
    dsimp only [zeroAliasWord, zeroMajor, zeroCanonicalForm, zeroCanonicalRelation, swapZeroRelation,
      invertZeroRelation, reversedPredicateUpdate, exchangedTargets, zeroRelationCode, swap,
      aEncoding, compareEncoding] <;> bv_decide

private theorem zeroAliasesRecord (width : BitVec 1) (rel : ZeroRelation) (update : AliasUpdate)
    (unit : UnitCode) (address : Word) (index : BitVec 2) (qp p1 p2 : BitVec 6) (src : BitVec 7) :
    let raw := zeroAliasWord width rel update qp p1 p2 src
    let (dst1, dst2) := swap (exchangedTargets update) p1 p2
    aRecord (zeroCanonicalForm width (zeroMajor update) (zeroCanonicalRelation rel update))
      unit raw address (index.zeroExtend 8) =
      compareRecord unit raw address index qp dst1 dst2 0 src 0 0 := by
  cases rel <;> cases update <;>
    dsimp only [zeroAliasWord, zeroMajor, zeroCanonicalForm, zeroCanonicalRelation, swapZeroRelation,
      invertZeroRelation, reversedPredicateUpdate, exchangedTargets, zeroRelationCode, swap,
      aRecord, aRecordTail, aQualifier, aR1, aR2, aR3, aPred, aBranchRegister, aStatusField,
      aFpPrecision, aImm, aPredUpdate, updateByRegister, updateByImmediate, memAcquire, memRelease,
      aUnc, aClearP2, aCheckFp, fpLoadAttributes, reg, compareRecord] <;> bv_decide

private theorem zeroAliasesSemantics (width : BitVec 1) (rel : ZeroRelation) (update : AliasUpdate)
    (value : Word) (qualifies nat : Bool) :
    sdmZeroAliasState width rel update value qualifies nat =
      predicateWrites update (zeroRelationOfWidth width rel value 0) qualifies nat := by
  have ordered : zeroRelationOfWidth width (zeroCanonicalRelation rel update) 0 value =
      (zeroRelationOfWidth width rel value 0 != reversedPredicateUpdate update) := by
    cases rel <;> cases update <;>
      dsimp only [zeroCanonicalRelation, swapZeroRelation, invertZeroRelation, reversedPredicateUpdate,
        zeroRelationOfWidth, zeroRelation] <;> bv_decide
  simp only [sdmZeroAliasState, ordered]
  generalize zeroRelationOfWidth width rel value 0 = comparison
  cases update <;> cases comparison <;> cases qualifies <;> cases nat <;> rfl

theorem sdmZeroAliasesOfBundle (width : BitVec 1) (decode : BitVec 4 → ZeroRelation → FormDecoder)
    (complete : ∀ rel update, BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (zeroCanonicalForm width (zeroMajor update) (zeroCanonicalRelation rel update))
      (decode (zeroMajor update) (zeroCanonicalRelation rel update))) :
    SdmZeroCompareAliasContract width decode := by
  refine ⟨?_, zeroAliasesSemantics width⟩
  intro rel update low high address index qp p1 p2 src legal slot
  rw [((complete rel update) low high address index).1]
  have template : validTemplate (templateBits low) = true ∧ index < 3 := ⟨legal.1, legal.2.1⟩
  let form := zeroCanonicalForm width (zeroMajor update) (zeroCanonicalRelation rel update)
  let raw := zeroAliasWord width rel update qp p1 p2 src
  let execUnit := templateUnit reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (templateBits low) index
  have encoded : formUnit mUnit iUnit bUnit fUnit form execUnit raw ∧ aEncoding form raw :=
    ⟨legal.2.2, zeroAliasesEncoded width rel update qp p1 p2 src⟩
  simp only [aBundle, if_pos template, aOpcode, slot]
  split
  · exact zeroAliasesRecord width rel update execUnit address index qp p1 p2 src
  · rename_i rejected
    exact False.elim (rejected encoded)

end FullDecodeImplementation
