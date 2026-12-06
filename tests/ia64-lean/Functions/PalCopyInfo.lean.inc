/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace FunctionSpec

-- SDM Vol. 2 PAL_COPY_INFO and PAL_COPY_PAL (pp. 2:388–389).
def copyInfoPhysical (psr : Word) : Prop :=
  psr.getLsbD 36 = false ∧ psr.getLsbD 17 = false ∧ psr.getLsbD 27 = false

def copyInfoSuccess (file : RegisterFile) (size alignment : Word) (reg : Nat) : Word :=
  if reg = 8 then 0 else if reg = 9 then size else if reg = 10 then alignment
  else if reg = 11 then 0 else file reg

def CopyInfoResult (file output : RegisterFile) (size alignment : Word) : Prop :=
  if file 29 = 0 ∧ file 30 = 0 then output = copyInfoSuccess file size alignment
  else output = palStatusWords file (-2) ∨ output = palStatusWords file (-3)

def ValidCopyGeometry (size alignment payload : Nat) : Prop :=
  0 < payload ∧ payload ≤ size ∧ 4096 ≤ alignment ∧ alignment ≤ 1048576 ∧
    ∃ n : Nat, alignment = 2 ^ n

end FunctionSpec

namespace FunctionImplementation
open FunctionSpec

-- Extract the capacity/alignment accepted by the paired relocation
-- procedure and count the words it stores on a successful copy.
def copyPalMinimumSize : Word := @COPY_SIZE@
def copyPalAlignment : Word := @COPY_ALIGN@
def copyPalPayloadBytes : Nat := @PAYLOAD_BYTES@

def cCopyInfo (file : RegisterFile) : RegisterFile :=
  if file 29 = 0 ∧ file 30 = 0 then fun reg =>
    if reg = 11 then 0 else if reg = 10 then @COPY_ALIGN@
    else if reg = 9 then @COPY_SIZE@ else if reg = 8 then 0 else file reg
  else if file 29 = 1 then cReturnStatus file (-3)
  else cReturnStatus file (-2)

private theorem copyInfo_matches (file : RegisterFile) :
    CopyInfoResult file (cCopyInfo file) copyPalMinimumSize copyPalAlignment := by
  unfold CopyInfoResult cCopyInfo
  split
  · funext reg
    by_cases h8 : reg = 8 <;> by_cases h9 : reg = 9 <;>
      by_cases h10 : reg = 10 <;> by_cases h11 : reg = 11 <;>
      simp_all [copyInfoSuccess, copyPalMinimumSize, copyPalAlignment]
  · split
    · exact Or.inr (returnStatus_matches _ _)
    · exact Or.inl (returnStatus_matches _ _)

theorem copyInfoPortal (s : PortalState) (entry : Word) (identity tlb : Option Word)
    (perm : Byte) (selector : s.gr 28 = 30) (_physical : copyInfoPhysical s.psr)
    (psr : staticCallPsr s.psr) (aligned : s.b0 &&& 15 = 0)
    (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = false ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧
      cStaticService s (cCopyInfo s.gr) = queryReturn s (cCopyInfo s.gr) ∧
      CopyInfoResult s.gr (cCopyInfo s.gr) copyPalMinimumSize copyPalAlignment ∧
      ValidCopyGeometry copyPalMinimumSize.toNat copyPalAlignment.toNat copyPalPayloadBytes := by
  have portal := normalQueryPortal 30 s entry identity tlb perm (cCopyInfo s.gr) (cCopyInfo s.gr)
    selector (by decide) (by decide) psr aligned mapped rfl
  obtain ⟨entryOK, routed, stacked, resumes, exits, noTrap, result⟩ := portal
  refine ⟨entryOK, routed, stacked, resumes, exits, noTrap, result, copyInfo_matches s.gr, ?_⟩
  exact ⟨by decide, by decide, by decide, by decide, 12, by decide⟩

end FunctionImplementation
