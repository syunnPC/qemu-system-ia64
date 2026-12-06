/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace NativeBrFamily

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Flags GenericIR Label)
open NativeTransferEmission (Kind Options Instruction)
open NativeBranchRead (Branches)
open IA64GenericBookkeeping (moveIR)

set_option maxHeartbeats 3000000

def readCode (f : Options) (x : Instruction) : List GenericIR :=
  NativeTransferEmission.writeReadResult f x.slot (.br x.branch)
    (NativeTransferEmission.knownNat f x.slot.dst)
    (NativeTransferEmission.specDirty f x.slot.dst) (NativeTransferEmission.specNatClear f x.slot.dst)

def writeCode (x : Instruction) : List GenericIR :=
  moveIR (.br x.branch) (NativeTransferEmission.grSource x.slot.dst)

def executeBrRead (s : IA64Tcg.State Branches) : List GenericIR → Option NativeIpFamily.View
  | .movI64 (.gr dst) (.br src) :: ops =>
      NativeIpFamily.execute (NativeIpFamily.view s) (.movI64 (.gr dst) (.literal (s.other src)) :: ops)
  | _ => none

def executeBrWrite (s : IA64Tcg.State Branches) : List GenericIR → Option Branches
  | [.movI64 (.br dst) (.gr src)] => some (IA64Tcg.update s.other dst (IA64Tcg.SDM.value s src))
  | [.movI64 (.br dst) (.literal value)] => some (IA64Tcg.update s.other dst value)
  | _ => none

theorem readBodyPublished (host : IA64HelperEmitters.Host) (f : Options) (x : Instruction) (site : Nat) :
    NativeTransferEmission.cBody .fromBranch x f host site =
      NativeTransferEmission.checkFrame (NativeTransferEmission.helper f) f site x.slot ++ readCode f x := by
  rw [NativeTransferEmission.body_matches]
  rfl

theorem writeBodyPublished (host : IA64HelperEmitters.Host) (f : Options) (x : Instruction) (site : Nat) :
    NativeTransferEmission.cBody .toBranch x f host site =
      NativeTransferEmission.checkNaT (NativeTransferEmission.helper f) site x.slot
        (NativeTransferEmission.knownNat f x.slot.dst) ++ writeCode x := by
  rw [NativeTransferEmission.body_matches]
  rfl

theorem readData (s : IA64Tcg.State Branches) (f : Options) (x : Instruction)
    (target : IA64Tcg.SDM.legalTarget s x.slot.dst = true)
    (sound : NativeTransferEmission.knownNat f x.slot.dst = some false → IA64Tcg.SDM.nat s x.slot.dst = false) :
    executeBrRead s (readCode f x) =
      some (NativeIpFamily.view (IA64Tcg.SDM.commit s x.slot.dst (s.other x.branch) false)) := by
  have nz : x.slot.dst ≠ 0 := by
    intro zero
    simp [IA64Tcg.SDM.legalTarget, zero] at target
  let i := {x.slot with ip := s.other x.branch}
  have writes := NativeIpFamily.executeWrite s i f target sound
  unfold readCode NativeIpFamily.writeCode at *
  simp only [NativeTransferEmission.writeReadResult, if_neg nz] at *
  change NativeIpFamily.execute (NativeIpFamily.view s) _ = _
  simpa [i, nz, moveIR] using writes

theorem writeData (s : IA64Tcg.State Branches) (x : Instruction) :
    executeBrWrite s (writeCode x) =
      some (IA64Tcg.update s.other x.branch (IA64Tcg.SDM.value s x.slot.dst)) := by
  by_cases source : x.slot.dst = 0 <;>
    simp [writeCode, NativeTransferEmission.grSource, IA64Tcg.SDM.value, source, moveIR, executeBrWrite]

theorem qualifier (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (flags : Flags)
    (sound : ∀ b, NativeRegisterEmission.specFact flags.zero flags.one i.qp = some b →
      IA64Tcg.SDM.qualified s i.qp = b) :
    NativeIpFamily.cPredicate flags s i = IA64Tcg.SDM.qualified s i.qp := by
  unfold NativeIpFamily.cPredicate
  rw [NativeRegisterEmission.cachedQualifier_matches]
  cases value : NativeRegisterEmission.specFact flags.zero flags.one i.qp
  · rfl
  · exact (sound _ value).symm

def cRead (s : IA64Tcg.State Branches) (flags : Flags) (f : Options) (x : Instruction) :
    Option NativeIpFamily.Result :=
  if !NativeIpFamily.cPredicate flags s x.slot then some (.nullified (NativeIpFamily.view s))
  else if !NativeIpFamily.cFrameAllows f s x.slot then
    some (.illegal x.slot.ip x.slot.raw x.slot.ri (NativeIpFamily.view s))
  else (executeBrRead s (readCode f x)).map .committed

def sdmRead (s : IA64Tcg.State Branches) (x : Instruction) : NativeIpFamily.Result :=
  if !IA64Tcg.SDM.qualified s x.slot.qp then .nullified (NativeIpFamily.view s)
  else if !IA64Tcg.SDM.legalTarget s x.slot.dst then
    .illegal x.slot.ip x.slot.raw x.slot.ri (NativeIpFamily.view s)
  else .committed (NativeIpFamily.view (IA64Tcg.SDM.commit s x.slot.dst (s.other x.branch) false))

theorem readStep (s : IA64Tcg.State Branches) (flags : Flags) (f : Options) (x : Instruction)
    (q : ∀ b, NativeRegisterEmission.specFact flags.zero flags.one x.slot.qp = some b →
      IA64Tcg.SDM.qualified s x.slot.qp = b)
    (sof : f.checkedSof.toNat ≤ s.sof)
    (nat : NativeTransferEmission.knownNat f x.slot.dst = some false → IA64Tcg.SDM.nat s x.slot.dst = false) :
    cRead s flags f x = some (sdmRead s x) := by
  unfold cRead sdmRead
  rw [qualifier s x.slot flags q, NativeIpFamily.framePublication f s x.slot sof]
  cases qp : IA64Tcg.SDM.qualified s x.slot.qp
  · simp [qp]
  · cases valid : IA64Tcg.SDM.legalTarget s x.slot.dst
    · simp [qp, valid]
    · simp [qp, valid, readData s f x valid nat]

inductive WriteResult where
  | nullified (br : Branches)
  | natConsumption (slotAddress : Word) (br : Branches)
  | committed (br : Branches)

def cNat (s : IA64Tcg.State Branches) (f : Options) (i : IA64Tcg.Slot) : Bool :=
  (NativeTransferEmission.knownNat f i.dst).getD (IA64Tcg.SDM.nat s i.dst)

def cWrite (s : IA64Tcg.State Branches) (flags : Flags) (f : Options) (x : Instruction) : Option WriteResult :=
  if !NativeIpFamily.cPredicate flags s x.slot then some (.nullified s.other)
  else if cNat s f x.slot then some (.natConsumption (x.slot.ip ||| BitVec.ofNat 64 x.slot.ri.val) s.other)
  else (executeBrWrite s (writeCode x)).map .committed

def sdmWrite (s : IA64Tcg.State Branches) (x : Instruction) : WriteResult :=
  if !IA64Tcg.SDM.qualified s x.slot.qp then .nullified s.other
  else if IA64Tcg.SDM.nat s x.slot.dst then
    .natConsumption (x.slot.ip ||| BitVec.ofNat 64 x.slot.ri.val) s.other
  else .committed (IA64Tcg.update s.other x.branch (IA64Tcg.SDM.value s x.slot.dst))

theorem writeStep (s : IA64Tcg.State Branches) (flags : Flags) (f : Options) (x : Instruction)
    (q : ∀ b, NativeRegisterEmission.specFact flags.zero flags.one x.slot.qp = some b →
      IA64Tcg.SDM.qualified s x.slot.qp = b)
    (nat : ∀ b, NativeTransferEmission.knownNat f x.slot.dst = some b → IA64Tcg.SDM.nat s x.slot.dst = b) :
    cWrite s flags f x = some (sdmWrite s x) := by
  have known : cNat s f x.slot = IA64Tcg.SDM.nat s x.slot.dst := by
    unfold cNat
    cases h : NativeTransferEmission.knownNat f x.slot.dst
    · rfl
    · exact (nat _ h).symm
  rw [cWrite, sdmWrite, qualifier s x.slot flags q, known]
  cases qp : IA64Tcg.SDM.qualified s x.slot.qp <;>
    cases consumed : IA64Tcg.SDM.nat s x.slot.dst <;> simp [qp, consumed, writeData]

def ReadFamily : Prop :=
  ∀ (s : IA64Tcg.State Branches) (flags : Flags) (f : Options)
    (host : IA64HelperEmitters.Host) (site : Nat) (low high ip : Word) (index : BitVec 2),
  Kind.encoding .fromBranch low high index →
  let x := Kind.record .fromBranch (slotBits low high index) ip index
  (∀ b, NativeRegisterEmission.specFact flags.zero flags.one x.slot.qp = some b →
    IA64Tcg.SDM.qualified s x.slot.qp = b) →
  f.checkedSof.toNat ≤ s.sof →
  (NativeTransferEmission.knownNat f x.slot.dst = some false → IA64Tcg.SDM.nat s x.slot.dst = false) →
  let actual := Kind.project .fromBranch (bundleMOV_BRGR low high ip index)
  NativeTransferEmission.cBody .fromBranch actual f host site =
    NativeTransferEmission.checkFrame (NativeTransferEmission.helper f) f site x.slot ++ readCode f x ∧
    cRead s flags f x = some (sdmRead s x)

def WriteFamily : Prop :=
  ∀ (s : IA64Tcg.State Branches) (flags : Flags) (f : Options)
    (host : IA64HelperEmitters.Host) (site : Nat) (low high ip : Word) (index : BitVec 2),
  Kind.encoding .toBranch low high index →
  let x := Kind.record .toBranch (slotBits low high index) ip index
  NativeRegisterWrite.sourceDefined s x.slot →
  (∀ b, NativeRegisterEmission.specFact flags.zero flags.one x.slot.qp = some b →
    IA64Tcg.SDM.qualified s x.slot.qp = b) →
  (∀ b, NativeTransferEmission.knownNat f x.slot.dst = some b → IA64Tcg.SDM.nat s x.slot.dst = b) →
  let actual := Kind.project .toBranch (bundleMOV_GRBR low high ip index)
  NativeTransferEmission.cBody .toBranch actual f host site =
    NativeTransferEmission.checkNaT (NativeTransferEmission.helper f) site x.slot
      (NativeTransferEmission.knownNat f x.slot.dst) ++ writeCode x ∧
    cWrite s flags f x = some (sdmWrite s x)

def Family : Prop :=
  Kind.encoding .fromBranch 0x10000000000000#64 0x6200#64 1 ∧
  Kind.encoding .toBranch 0x800000000000000#64 0x38000#64 1 ∧
  NativeTransferEmission.Contract .fromBranch ∧ NativeTransferEmission.Contract .toBranch ∧
  ReadFamily ∧ WriteFamily

theorem family : Family := by
  refine ⟨?_, ?_, NativeTransferEmission.fromBranchPublication, NativeTransferEmission.toBranchPublication, ?_, ?_⟩
  · unfold Kind.encoding NativeBranchRead.sdmEncoding
    decide
  · unfold Kind.encoding NativeBranchWrite.sdmEncoding
    decide
  · intro s flags f host site low high ip index admitted x qp frame nat actual
    have same : actual = x := NativeTransferEmission.record_matches .fromBranch low high ip index admitted
    rw [same]
    exact ⟨readBodyPublished host f x site, readStep s flags f x qp frame nat⟩
  · intro s flags f host site low high ip index admitted x _defined qp nat actual
    have same : actual = x := NativeTransferEmission.record_matches .toBranch low high ip index admitted
    rw [same]
    exact ⟨writeBodyPublished host f x site, writeStep s flags f x qp nat⟩

end NativeBrFamily
