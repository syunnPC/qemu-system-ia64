/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64.System

-- Intel SDM Vol. 2 PAL_MC_DRAIN, when no outstanding transactions can fail.
def drainedPalResult (arg1 arg2 arg3 : Word) : Word × Word × Word × Word :=
  (if arg1 = 0 ∧ arg2 = 0 ∧ arg3 = 0 then 0 else -2, 0, 0, 0)

end IA64.System
