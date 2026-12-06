/- SPDX-License-Identifier: GPL-2.0-or-later -/

-- PSR bits follow Intel Itanium SDM Vol. 2, Processor Status Register.
def readyFp (x : RegionInput) : Bool :=
  let lowerBankUsed := x.frLo.extractLsb' 0 32 != 0
  let upperBankUsed := x.frLo.extractLsb' 32 32 != 0 || x.frHi != 0
  let noInputNaT := (x.frLo &&& x.frNatLo) == 0 && (x.frHi &&& x.frNatHi) == 0
  noInputNaT && (!lowerBankUsed || !x.psr.getLsbD 18) &&
    (!upperBankUsed || (!x.psr.getLsbD 19 && x.rrbFr == 0 && x.materializedRrbFr == 0))

def readyRegion (x : RegionInput) : Bool :=
  let suppressed := x.psr.getLsbD 37 || x.psr.getLsbD 38 || x.psr.getLsbD 39 ||
    x.psr.getLsbD 43 || x.psr.getLsbD 45
  let preciseNative := x.psr.getLsbD 13 && !x.psr.getLsbD 1 && !x.psr.getLsbD 24 &&
    !x.psr.getLsbD 26 && !x.psr.getLsbD 34 && !x.psr.getLsbD 40 && !suppressed
  let entry := x.tbEntry.getLsbD 0 || (preciseNative && x.natLo == 0 && x.natHi == 0)
  entry && decide (x.minSof ≤ x.sof) && x.rrbGr == 0 && x.rrbPr == 0 &&
    (x.flags.getLsbD 0 == x.fullAlat.getLsbD 0) &&
    ((x.frLo == 0 && x.frHi == 0) || readyFp x)
