/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Compare.PredicateEffects

open IA64Alu

abbrev File := Predicate → Word

private def word (value : Bool) : Word := if value then 1 else 0

-- Execute the commit block after the source relation has been evaluated.
private def commit (pending : Option Label) (regs : File) : List Operation → Option File
  | [] => if pending.isNone then some regs else none
  | .label target :: rest =>
    commit (if pending = some target then none else pending) regs rest
  | step :: rest =>
    if pending.isSome then commit pending regs rest
    else match step with
    | .branch nonzero (.constant condition) target =>
      commit (if (condition != 0) == nonzero then some target else none) regs rest
    | .jump target => commit (some target) regs rest
    | .value ⟨.mov, [.pr p, .constant value]⟩ =>
      commit none (fun q => if q = p then value else regs q) rest
    | _ => none

private def writePair (regs : File) (p q : Predicate) (first second : Word) : File :=
  fun i => if q ≠ 0 ∧ i = q then second else if p ≠ 0 ∧ i = p then first else regs i

-- SDM volume 3, pages 3:262, 3:264 and 3:267.
def sdmCommit (mode : Update) (p q : Predicate) (yes : Bool) (regs : File) : File :=
  match mode with
  | .complement => writePair regs p q (word yes) (word (!yes))
  | .andBoth => if yes then regs else writePair regs p q 0 0
  | .orBoth => if yes then writePair regs p q 1 1 else regs
  | .orAndComplement => if yes then writePair regs p q 1 0 else regs

def commitRun (mode : Update) (p q : Predicate) (yes : Bool) (regs : File) : Option File :=
  commit none regs (cTestWrite mode p q (boolWord yes) (boolWord (!yes)))

theorem commitEffects (mode : Update) (p q : Predicate) (yes : Bool) (regs : File) :
    commitRun mode p q yes regs = some (sdmCommit mode p q yes regs) := by
  cases mode <;> cases yes <;> by_cases hp : p = 0 <;> by_cases hq : q = 0 <;>
    simp [commitRun, commit, cTestWrite, boolWord, sdmCommit, word, clears, targetMov, guarded, move,
      hp, hq]
  all_goals unfold writePair; simp [hp, hq]

theorem p0Retained (mode : Update) (p q : Predicate) (yes : Bool) (regs : File) :
    sdmCommit mode p q yes regs 0 = regs 0 := by
  cases mode <;> cases yes <;> simp [sdmCommit, writePair, word] <;>
    (by_cases hp : p = 0 <;> by_cases hq : q = 0 <;> simp_all [Ne.symm])

theorem zeroSenseSwap (p q : Predicate) (relation : Bool) (regs : File) (distinct : p ≠ q) :
    sdmCommit .complement q p (!relation) regs = sdmCommit .complement p q relation regs := by
  funext i
  cases relation <;> by_cases pi : i = p <;> by_cases qi : i = q <;>
    simp_all [sdmCommit, writePair, word]

private def withNaTGuard (mode : Update) (fact : PackedNaTFact) (nat yes : Bool)
    (p q : Predicate) : List Operation :=
  let commitOps := cTestWrite mode p q (boolWord yes) (boolWord (!yes))
  match cNaTRoute mode p q .clear fact with
  | .normal => commitOps
  | .knownNaT writes => writes
  | .check _ _ guard => guard (boolWord nat) ++ commitOps ++ [.label .done]

def bitCommitRun (mode : Update) (fact : PackedNaTFact) (nat yes : Bool)
    (p q : Predicate) (regs : File) : Option File :=
  commit none regs (withNaTGuard mode fact nat yes p q)

def sdmBitCommit (mode : Update) (nat yes : Bool) (p q : Predicate) (regs : File) : File :=
  if nat then
    match mode with
    | .complement | .andBoth => writePair regs p q 0 0
    | .orBoth | .orAndComplement => regs
  else sdmCommit mode p q yes regs

theorem bitGuardEffects (mode : Update) (fact : PackedNaTFact) (nat yes : Bool)
    (p q : Predicate) (regs : File) (clear : fact = .clear → nat = false)
    (set : fact = .set → nat = true) :
    bitCommitRun mode fact nat yes p q regs = some (sdmBitCommit mode nat yes p q regs) := by
  cases mode <;> cases fact <;> cases nat <;> cases yes <;>
    by_cases hp : p = 0 <;> by_cases hq : q = 0 <;>
    simp_all [bitCommitRun, withNaTGuard, cNaTRoute, commit, cTestWrite, sdmBitCommit, sdmCommit,
      boolWord, word, clears, targetMov, guarded, move]
  all_goals unfold writePair; simp [hp, hq]

open FullDecodeSpec FullDecodeImplementation

inductive Family where
  | tbit | tnat | tf

inductive DirectForm where
  | z | zUnc | zAnd | nzAnd | zOr | nzOr | zOrAndcm | nzOrAndcm

def opcode (family : Family) (form : DirectForm) : TestOpcode :=
  let nz := match form with
    | .nzAnd | .nzOr | .nzOrAndcm => true
    | _ => false
  match family, nz with
  | .tbit, false => .TBIT_Z
  | .tbit, true => .TBIT_NZ
  | .tnat, false => .TNAT_Z
  | .tnat, true => .TNAT_NZ
  | .tf, false => .TF_Z
  | .tf, true => .TF_NZ

def update : DirectForm → Update
  | .z | .zUnc => .complement
  | .zAnd | .nzAnd => .andBoth
  | .zOr | .nzOr => .orBoth
  | .zOrAndcm | .nzOrAndcm => .orAndComplement

def unconditional : DirectForm → Bool
  | .zUnc => true
  | _ => false

-- SDM table 4-23, with distinct destinations p1=1 and p2=2.
private def witnessSlot (family : Family) (form : DirectForm) : Word :=
  let kind := match family with
    | .tbit => 0
    | .tnat => 1 <<< (13 : Nat)
    | .tf => (1 <<< (13 : Nat)) ||| (1 <<< (19 : Nat))
  let extension := match form with
    | .z => 0
    | .zUnc => 1 <<< (12 : Nat)
    | .zAnd => 1 <<< (36 : Nat)
    | .nzAnd => (1 <<< (36 : Nat)) ||| (1 <<< (12 : Nat))
    | .zOr => 1 <<< (33 : Nat)
    | .nzOr => (1 <<< (33 : Nat)) ||| (1 <<< (12 : Nat))
    | .zOrAndcm => (1 <<< (33 : Nat)) ||| (1 <<< (36 : Nat))
    | .nzOrAndcm => (1 <<< (33 : Nat)) ||| (1 <<< (36 : Nat)) ||| (1 <<< (12 : Nat))
  (5 <<< (37 : Nat)) ||| kind ||| extension ||| (1 <<< (6 : Nat)) ||| (2 <<< (27 : Nat))

theorem directWitnesses (family : Family) (form : DirectForm) :
    ∃ low high : Word,
      let tag := opcode family form
      let wire := testDecode tag low high 0 1
      wire.getLsbD 394 = true ∧
        testUpdate (wire.extractLsb' 18 2) = update form ∧
        wire.getLsbD 12 = unconditional form := by
  let raw := witnessSlot family form
  refine ⟨raw <<< (46 : Nat), raw >>> (18 : Nat), ?_⟩
  dsimp only
  rw [(testDecode_complete (opcode family form) _ _ 0 1).1]
  cases family <;> cases form <;> decide

private def qualifierValue (regs : File) (saved : Word) : ValueArgument → Word
  | .pr pr => if pr = 0 then 1 else regs pr
  | .temporary 4 => saved
  | .constant v => v
  | _ => 0

private def saveQualifier (regs : File) : List Operation → Word
  | [.value ⟨.mov, [.temporary 4, input]⟩] => qualifierValue regs 0 input
  | _ => 0

private def resolveUnc (regs : File) (saved : Word) : Operation → List Operation
  | .value ⟨.movcond .eq, [.pr dst, qual, .constant 0, .constant 0, .pr _]⟩ =>
    if qualifierValue regs saved qual = 0 then [move (.pr dst) (.constant 0)] else []
  | op => [op]

def qualification (i : SlotInput) (known : Option Bool) (regs : File) : Bool × Option File :=
  let (copy, source) := copiedQualifier i known
  let saved := saveQualifier regs copy
  let taken := match cPredicateGate i.common.qp known with
    | .nullified => false
    | .direct => true
    | .skipWhen _ _ => qualifierValue regs saved source != 0
  let ops := (uncWrites i known source).flatMap (resolveUnc regs saved)
  (taken, commit none regs ops)

def sdmQualification (i : SlotInput) (regs : File) : Bool × Option File :=
  let taken := i.common.qp == 0 || regs i.common.qp != 0
  let after := if i.unc && !taken then writePair regs i.data.firstPredicate i.data.secondPredicate 0 0
    else regs
  (taken, some after)

theorem qualifierEffects (i : SlotInput) (known : Option Bool) (regs : File)
    (sound : ∀ b, known = some b → (i.common.qp == 0 || regs i.common.qp != 0) = b) :
    qualification i known regs = sdmQualification i regs := by
  by_cases qp0 : i.common.qp = 0
  · cases known with
    | some b =>
      obtain rfl : b = true := by simpa [qp0, eq_comm] using sound b rfl
      cases unc : i.unc <;>
        simp [qualification, sdmQualification, qp0, unc, copiedQualifier, cPredicateGate,
          originalQualifier, uncWrites, commit]
    | none =>
      cases unc : i.unc <;>
        by_cases hp : i.data.firstPredicate = 0 <;> by_cases hq : i.data.secondPredicate = 0 <;>
        simp [qualification, sdmQualification, qp0, unc, copiedQualifier, cPredicateGate,
          originalQualifier, uncWrites, commit, qualifierValue, resolveUnc, clearWhenFalse, guarded, hp, hq]
  · cases known with
    | some b =>
      have legal := sound b rfl
      cases b <;> simp [qp0] at legal <;> cases unc : i.unc <;>
        by_cases hp : i.data.firstPredicate = 0 <;> by_cases hq : i.data.secondPredicate = 0 <;>
        simp [qualification, sdmQualification, qp0, unc, copiedQualifier, cPredicateGate,
          originalQualifier, uncWrites, commit, resolveUnc, clears, guarded, targetMov, move, hp, hq,
          legal]
      all_goals (try unfold writePair); simp [hp, hq]
    | none =>
      cases unc : i.unc <;> by_cases old : regs i.common.qp = 0#64 <;>
        by_cases hp : i.data.firstPredicate = 0 <;> by_cases hq : i.data.secondPredicate = 0 <;>
        simp [qualification, sdmQualification, qp0, unc, copiedQualifier, cPredicateGate,
          originalQualifier, uncWrites, commit, qualifierValue, saveQualifier, resolveUnc,
          clearWhenFalse, guarded, move, old, hp, hq]
      all_goals (try unfold writePair); simp [hp, hq]

inductive Admission where
  | illegal
  | annuls (regs : File)
  | issues (regs : File)

def sourceAdmission (i : SlotInput) (known : Option Bool) (regs : File) : Option Admission :=
  let equal := i.data.firstPredicate == i.data.secondPredicate
  if i.unc && equal then some .illegal
  else
    let (taken, beforeIssue) := qualification i known regs
    if taken && equal then some .illegal
    else beforeIssue.map (fun next => if taken then .issues next else .annuls next)

def sdmAdmission (i : SlotInput) (regs : File) : Admission :=
  let qp := i.common.qp = 0 ∨ regs i.common.qp ≠ 0
  if i.data.firstPredicate = i.data.secondPredicate ∧ (qp ∨ i.unc = true) then .illegal
  else if qp then .issues regs
  else if i.unc then .annuls (writePair regs i.data.firstPredicate i.data.secondPredicate 0 0)
  else .annuls regs

theorem admissionEffects (i : SlotInput) (known : Option Bool) (regs : File)
    (sound : ∀ b, known = some b → (i.common.qp == 0 || regs i.common.qp != 0) = b) :
    sourceAdmission i known regs = some (sdmAdmission i regs) := by
  simp only [sourceAdmission, qualifierEffects i known regs sound, sdmQualification, sdmAdmission]
  by_cases same : i.data.firstPredicate = i.data.secondPredicate <;>
    cases unc : i.unc <;> by_cases qp0 : i.common.qp = 0 <;> by_cases old : regs i.common.qp = 0#64 <;>
    simp [same, unc, qp0, old]

def featureRun (o : Context) (nz : Bool) (i : Operands) (bits : BitVec 2)
    (features : Word) (regs : File) : Option File :=
  commit none regs (cTestBody o (if nz then .TF_NZ else .TF_Z) i bits features)

theorem featureCommitEffects (o : Context) (nz : Bool) (i : Operands) (bits : BitVec 2)
    (physical effective : Word) (regs : File)
    (feature : physical.getLsbD i.immediate.toNat = effective.getLsbD i.immediate.toNat) :
    featureRun o nz i bits physical regs =
      some (sdmCommit (testUpdate bits) i.firstPredicate i.secondPredicate
        (effective.getLsbD i.immediate.toNat == nz) regs) := by
  rw [← feature]
  let mode := testUpdate bits
  let selected := physical.getLsbD i.immediate.toNat == nz
  have run : featureRun o nz i bits physical regs =
      commitRun mode i.firstPredicate i.secondPredicate selected regs := by
    cases nz <;>
      cases hit : physical.getLsbD i.immediate.toNat <;>
      simp only [featureRun, cTestBody, commitRun, mode, selected, isBit, isFeature, isNonzero,
        Bool.false_eq_true, if_true, if_false,
        featureBit_matches, hit] <;> rfl
  exact run.trans (commitEffects mode i.firstPredicate i.secondPredicate selected regs)

theorem testWriteback :
    (∀ family form, ∃ low high : Word,
      let wire := testDecode (opcode family form) low high 0 1
      wire.getLsbD 394 = true ∧
        testUpdate (wire.extractLsb' 18 2) = update form ∧
        wire.getLsbD 12 = unconditional form) ∧
    (∀ mode p q yes regs, commitRun mode p q yes regs = some (sdmCommit mode p q yes regs)) ∧
    (∀ mode fact nat yes p q regs, (fact = .clear → nat = false) → (fact = .set → nat = true) →
      bitCommitRun mode fact nat yes p q regs = some (sdmBitCommit mode nat yes p q regs)) ∧
    (∀ mode p q yes regs, sdmCommit mode p q yes regs 0 = regs 0) ∧
    (∀ p q yes regs, p ≠ q →
      sdmCommit .complement q p (!yes) regs = sdmCommit .complement p q yes regs) ∧
    (∀ (i : SlotInput) known regs,
      (∀ b, known = some b → (i.common.qp == 0 || regs i.common.qp != 0) = b) →
      sourceAdmission i known regs = some (sdmAdmission i regs)) ∧
    (∀ (o : Context) nz (i : Operands) bits (physical effective : Word) regs,
      physical.getLsbD i.immediate.toNat = effective.getLsbD i.immediate.toNat →
      featureRun o nz i bits physical regs =
        some (sdmCommit (testUpdate bits) i.firstPredicate i.secondPredicate
          (effective.getLsbD i.immediate.toNat == nz) regs)) :=
  ⟨directWitnesses, commitEffects, bitGuardEffects, p0Retained, zeroSenseSwap,
    admissionEffects, featureCommitEffects⟩

end IA64Compare.PredicateEffects
