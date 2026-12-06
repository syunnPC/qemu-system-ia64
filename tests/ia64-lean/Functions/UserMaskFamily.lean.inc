/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace UserMaskFamily

open FullDecodeSpec
open UserMaskImmediateEmission (Kind)

def cMasked (kind : Kind) (p mask : Word) : Word :=
  let m := mask &&& 0x3e#64
  let src := if kind = .set then p ||| m else p &&& ~~~m
  let next := (p &&& ~~~0x3e#64) ||| (src &&& 0x3e#64)
  if p &&& 0x100000#64 = 0 then next
  else (next &&& ~~~4#64) ||| (p &&& 4#64)

-- Only the specified user-mask bits are writable. SP protects UP.
def sdmMask (p mask : Word) : Word :=
  mask &&& (if p.getLsbD 20 then 0x3a#64 else 0x3e#64)

def sdmUpdate (kind : Kind) (p mask : Word) : Word :=
  if kind = .set then p ||| sdmMask p mask else p &&& ~~~(sdmMask p mask)

theorem updateMatches (kind : Kind) (p mask : Word) :
    cMasked kind p mask = sdmUpdate kind p mask := by
  cases kind <;> unfold cMasked sdmUpdate sdmMask <;> bv_decide

inductive Outcome where
  | unchanged (psr : Word)
  | reservedRegisterField (psr : Word)
  | changed (psr : Word)

def cStep (kind : Kind) (psr mask : Word) (qualifier : Bool) : Outcome :=
  if !qualifier then .unchanged psr
  else if UserMaskImmediateEmission.reserved mask then .reservedRegisterField psr
  else .changed (cMasked kind psr mask)

def step (kind : Kind) (psr mask : Word) (qualifier : Bool) : Outcome :=
  if !qualifier then .unchanged psr
  else if mask &&& 0x3e#64 = mask then .changed (sdmUpdate kind psr mask)
  else .reservedRegisterField psr

theorem stepMatches (kind : Kind) (psr mask : Word) (qualifier : Bool) :
    cStep kind psr mask qualifier = step kind psr mask qualifier := by
  have valid : (mask &&& 0xffffffffffffffc1#64 = 0#64) ↔ mask &&& 0x3e#64 = mask := by bv_decide
  simp [cStep, step, UserMaskImmediateEmission.reserved, valid, updateMatches]

def Family (kind : Kind) : Prop :=
  (∃ low high index, UserMaskImmediateEmission.encoding kind low high index) ∧
  UserMaskImmediateEmission.FullContract kind ∧
  (∀ psr mask qualifier, cStep kind psr mask qualifier = step kind psr mask qualifier)

theorem setFamily : Family .set := by
  refine ⟨⟨0x400000000#64, 0, 0, ?_⟩, UserMaskImmediateEmission.sumCompletePublication, stepMatches .set⟩
  unfold UserMaskImmediateEmission.encoding aBundleEncoding formUnit aEncoding
    UserMaskImmediateEmission.format memorySystemEncoding
  decide

theorem resetFamily : Family .reset := by
  refine ⟨⟨0x500000000#64, 0, 0, ?_⟩, UserMaskImmediateEmission.rumCompletePublication, stepMatches .reset⟩
  unfold UserMaskImmediateEmission.encoding aBundleEncoding formUnit aEncoding
    UserMaskImmediateEmission.format memorySystemEncoding
  decide

end UserMaskFamily
