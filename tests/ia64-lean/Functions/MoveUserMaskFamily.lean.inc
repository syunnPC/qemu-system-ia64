/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace MoveUserMaskFamily

open FullDecodeSpec FullDecodeImplementation
open NativeTransferEmission (Kind Options)
open NativeRegisterEmission (Flags GenericIR)
open IA64GenericBookkeeping (andIR TcgValue)
set_option maxHeartbeats 3000000

def cRead (psr : Word) : Word := psr &&& 0x3e#64
def sdmRead (psr : Word) : Word := (psr.extractLsb' 0 6).zeroExtend 64

theorem readMatches (psr : Word) (reservedZero : psr.getLsbD 0 = false) :
    cRead psr = sdmRead psr := by
  unfold cRead sdmRead
  bv_decide

def cWrite (psr src : Word) : Word :=
  let next := (psr &&& ~~~0x3e#64) ||| (src &&& 0x3e#64)
  if psr &&& 0x100000#64 = 0 then next
  else (next &&& ~~~4#64) ||| (psr &&& 4#64)

def sdmWrite (psr src : Word) : Word :=
  let mask := if psr.getLsbD 20 then 0x3a#64 else 0x3e#64
  (psr &&& ~~~mask) ||| (src &&& mask)

theorem writeMatches (psr src : Word) : cWrite psr src = sdmWrite psr src := by
  unfold cWrite sdmWrite
  bv_decide

inductive Outcome where
  | unchanged (psr : Word)
  | natConsumption (psr : Word)
  | reservedRegisterField (psr : Word)
  | changed (psr : Word)

def cWriteStep (psr src : Word) (qualifier nat : Bool) : Outcome :=
  if !qualifier then .unchanged psr
  else if nat then .natConsumption psr
  else if src &&& 0xffffffffffffffc1#64 ≠ 0 then .reservedRegisterField psr
  else .changed (cWrite psr src)

def sdmWriteStep (psr src : Word) (qualifier nat : Bool) : Outcome :=
  if !qualifier then .unchanged psr
  else if nat then .natConsumption psr
  else if src &&& 0x3e#64 = src then .changed (sdmWrite psr src)
  else .reservedRegisterField psr

theorem writeStepMatches (psr src : Word) (qualifier nat : Bool) :
    cWriteStep psr src qualifier nat = sdmWriteStep psr src qualifier nat := by
  have valid : (src &&& 0xffffffffffffffc1#64 = 0#64) ↔ src &&& 0x3e#64 = src := by bv_decide
  simp [cWriteStep, sdmWriteStep, valid, writeMatches]

def readCode (f : Options) (site : Nat) (i : IA64Tcg.Slot) : List GenericIR :=
  NativeTransferEmission.writeReadResult f i (.statusMask site) (NativeTransferEmission.knownNat f i.dst)
    (NativeTransferEmission.specDirty f i.dst) (NativeTransferEmission.specNatClear f i.dst)

theorem readBody (host : IA64HelperEmitters.Host) (f : Options)
    (site : Nat) (x : NativeTransferEmission.Instruction) :
    NativeTransferEmission.cBody .fromUserMask x f host site =
      NativeTransferEmission.checkFrame (NativeTransferEmission.helper f) f site x.slot ++
      andIR (.statusMask site) .psr 0x3e ++ readCode f site x.slot := by
  rw [NativeTransferEmission.body_matches]
  simp only [NativeTransferEmission.expectedBody, NativeTransferEmission.body, readCode, List.append_assoc]

def resolveRead (site : Nat) (psr : Word) : GenericIR → GenericIR
  | .movI64 dst (.statusMask atSite) =>
      if atSite = site then .movI64 dst (.literal (cRead psr))
      else .movI64 dst (.statusMask atSite)
  | op => op

theorem resolveCode (f : Options) (site : Nat) (psr : Word) (i : IA64Tcg.Slot) :
    (readCode f site i).map (resolveRead site psr) =
      NativeIpFamily.writeCode f {i with ip := cRead psr} := by
  unfold readCode NativeIpFamily.writeCode NativeTransferEmission.writeReadResult
  split
  · rfl
  · have gm : (IA64GenericBookkeeping.moveIR (Label := NativeRegisterEmission.Label)
        (.gr i.dst) (.statusMask site)).map (resolveRead site psr) =
        IA64GenericBookkeeping.moveIR (.gr i.dst) (.literal (cRead psr)) := by
      simp [IA64GenericBookkeeping.moveIR, resolveRead]
    have dirty : (NativeTransferEmission.specDirty f i.dst).map (resolveRead site psr) =
        NativeTransferEmission.specDirty f i.dst := by
      unfold NativeTransferEmission.specDirty IA64GenericBookkeeping.orIR
      dsimp only
      split
      · rfl
      · split
        · rfl
        · split <;> simp [IA64GenericBookkeeping.moveIR, resolveRead]
    simp only [List.map_append, gm, dirty]
    split
    · rfl
    · congr 1
      unfold NativeTransferEmission.specNatClear
      dsimp only
      split
      · rfl
      · unfold andIR
        split
        · rfl
        · split <;> simp [IA64GenericBookkeeping.moveIR, resolveRead]

theorem readStep (flags : Flags) (f : Options) (site : Nat) (s : IA64Tcg.State α)
    (psr : Word) (i : IA64Tcg.Slot) (reservedZero : psr.getLsbD 0 = false)
    (predicate : ∀ b, NativeRegisterEmission.specFact flags.zero flags.one i.qp = some b →
      IA64Tcg.SDM.qualified s i.qp = b)
    (frame : f.checkedSof.toNat ≤ s.sof)
    (nat : NativeTransferEmission.knownNat f i.dst = some false → IA64Tcg.SDM.nat s i.dst = false) :
    (if !NativeIpFamily.cPredicate flags s i then some (.nullified (NativeIpFamily.view s))
     else if !NativeIpFamily.cFrameAllows f s i then some (.illegal i.ip i.raw i.ri (NativeIpFamily.view s))
     else (NativeIpFamily.execute (NativeIpFamily.view s) ((readCode f site i).map (resolveRead site psr))).map
       NativeIpFamily.Result.committed) =
    some (if !IA64Tcg.SDM.qualified s i.qp then .nullified (NativeIpFamily.view s)
      else if !IA64Tcg.SDM.legalTarget s i.dst then .illegal i.ip i.raw i.ri (NativeIpFamily.view s)
      else .committed (NativeIpFamily.view (IA64Tcg.SDM.commit s i.dst (sdmRead psr) false))) := by
  have qp : NativeIpFamily.cPredicate flags s i = IA64Tcg.SDM.qualified s i.qp := by
    unfold NativeIpFamily.cPredicate
    rw [NativeRegisterEmission.cachedQualifier_matches]
    cases fact : NativeRegisterEmission.specFact flags.zero flags.one i.qp
    · rfl
    · exact (predicate _ fact).symm
  rw [qp, NativeIpFamily.framePublication f s i frame, resolveCode]
  cases qualified : IA64Tcg.SDM.qualified s i.qp <;> simp only [qualified, Bool.not_false,
    Bool.not_true, Bool.false_eq_true, if_false, if_true]
  cases valid : IA64Tcg.SDM.legalTarget s i.dst <;> simp only [valid, Bool.not_false,
    Bool.not_true, Bool.false_eq_true, if_false, if_true]
  rw [NativeIpFamily.executeWrite s {i with ip := cRead psr} f valid nat]
  rw [readMatches psr reservedZero]
  rfl

theorem committedVisible (psr src : Word) (reservedZero : psr.getLsbD 0 = false) :
    cRead (cWrite psr src) = sdmRead (sdmWrite psr src) := by
  have zero : (cWrite psr src).getLsbD 0 = false := by
    unfold cWrite
    bv_decide
  rw [readMatches _ zero, writeMatches]

def Family : Prop :=
  Kind.encoding .fromUserMask 0x42100000800#64 0 0 ∧
  UserMaskWriteEmission.encoding 0x42900040000#64 0 0 ∧
  NativeTransferEmission.Contract .fromUserMask ∧ UserMaskWriteEmission.Contract ∧
  (∀ previous flags qp, SystemRegisterWriteEmission.cPkrExitRequest previous flags qp =
    SystemRegisterWriteEmission.pkrExitRequest previous flags qp) ∧
  (∀ psr src, psr.getLsbD 0 = false →
    cRead (cWrite psr src) = sdmRead (sdmWrite psr src)) ∧
  (∀ (host : IA64HelperEmitters.Host) (f : Options) (site : Nat)
     (x : NativeTransferEmission.Instruction),
     NativeTransferEmission.cBody .fromUserMask x f host site =
       NativeTransferEmission.checkFrame (NativeTransferEmission.helper f) f site x.slot ++
       andIR (.statusMask site) .psr 0x3e ++ readCode f site x.slot) ∧
  (∀ (flags : Flags) (f : Options) (site : Nat) (s : IA64Tcg.State Unit)
     (psr : Word) (i : IA64Tcg.Slot), psr.getLsbD 0 = false →
     (∀ b, NativeRegisterEmission.specFact flags.zero flags.one i.qp = some b →
       IA64Tcg.SDM.qualified s i.qp = b) →
     f.checkedSof.toNat ≤ s.sof →
     (NativeTransferEmission.knownNat f i.dst = some false → IA64Tcg.SDM.nat s i.dst = false) →
     (if !NativeIpFamily.cPredicate flags s i then some (.nullified (NativeIpFamily.view s))
      else if !NativeIpFamily.cFrameAllows f s i then some (.illegal i.ip i.raw i.ri (NativeIpFamily.view s))
      else (NativeIpFamily.execute (NativeIpFamily.view s) ((readCode f site i).map (resolveRead site psr))).map
        NativeIpFamily.Result.committed) =
     some (if !IA64Tcg.SDM.qualified s i.qp then .nullified (NativeIpFamily.view s)
     else if !IA64Tcg.SDM.legalTarget s i.dst then .illegal i.ip i.raw i.ri (NativeIpFamily.view s)
     else .committed (NativeIpFamily.view (IA64Tcg.SDM.commit s i.dst (sdmRead psr) false)))) ∧
  (∀ psr src qualifier nat, cWriteStep psr src qualifier nat = sdmWriteStep psr src qualifier nat)

theorem family : Family := by
  refine ⟨?_, ?_, NativeTransferEmission.fromUserMaskPublication,
    UserMaskWriteEmission.bundlePublication, SystemRegisterWriteEmission.pkrExitRequestPublication,
    committedVisible, readBody, readStep, writeStepMatches⟩
  · unfold Kind.encoding aBundleEncoding formUnit aEncoding memorySystemEncoding
    decide
  · unfold UserMaskWriteEmission.encoding UserMaskWriteEmission.format aBundleEncoding formUnit
      aEncoding memorySystemEncoding
    decide

end MoveUserMaskFamily
