/- SPDX-License-Identifier: GPL-2.0-or-later -/

theorem staticPal@INDEX@ (s : PortalState) (entry : Word)
    (identity tlb : Option Word) (perm : Byte) (selector : s.gr 28 = @INDEX@)
    (mode : staticCallMode @INDEX@ s.psr) (status : staticCallPsr s.psr)
    (aligned : s.b0 &&& 15 = 0) (mapped : mapsPortal s entry identity tlb perm) :
    cMatchesEntry s.psr s.ip entry identity tlb perm = true ∧
      cPalRoutesDefault (s.gr 28) = true ∧ cPalPopsFrame (s.gr 28) = false ∧
      cPortalResumes 0 = false ∧ cPortalExits 0 = false ∧
      cNormalReturnNoTrap s.psr true = true ∧ cStaticPortal s = staticUnsupported s := by
  apply staticPortalContinuation s entry identity tlb perm _ _ status aligned mapped
  · rw [selector]
    decide
  · simpa only [selector] using mode
