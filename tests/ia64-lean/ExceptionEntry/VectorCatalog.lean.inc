/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

set_option maxRecDepth 8192

inductive ArchitecturalVector where
  | pal
  | native (offset : Nat)
  | ia32 (offset : Nat)
  deriving DecidableEq, Repr

-- Intel Itanium SDM 2.3 vol. 2, tables 5-6 and 5-7. The input is the
-- architectural interruption priority number, not a QEMU exception ID.
def sdmByPriority : Nat → Option ArchitecturalVector
  | 1 | 2 | 3 | 4 => some .pal
  | 5 => some (.native 0x3000)
  | 6 => some (.native 0x3400)
  | 7 | 35 | 36 | 38 | 40 | 44 | 45 | 46 => some (.native 0x5400)
  | 8 | 51 => some (.native 0x1400)
  | 9 | 52 => some (.native 0x1000)
  | 10 | 23 | 53 => some (.native 0x0000)
  | 11 | 54 => some (.native 0x0800)
  | 12 | 25 | 55 => some (.native 0x5000)
  | 13 | 26 | 43 | 56 => some (.native 0x5600)
  | 14 | 57 => some (.native 0x1c00)
  | 15 | 28 | 58 => some (.native 0x5100)
  | 16 | 59 => some (.native 0x5300)
  | 17 | 61 => some (.native 0x2800)
  | 18 | 31 | 62 => some (.native 0x5900)
  | 19 | 72 | 74 => some (.native 0x5e00)
  | 20 | 21 | 32 | 41 | 42 | 49 | 50 | 64 | 66 | 67 | 68 | 69 | 79 | 80 | 82 | 83 | 84 =>
    some (.ia32 0x6900)
  | 22 => some (.native 0x0c00)
  | 24 => some (.native 0x0400)
  | 27 => some (.native 0x1800)
  | 29 => some (.native 0x5200)
  | 30 => some (.native 0x2400)
  | 33 | 34 | 65 | 77 | 78 => some (.ia32 0x6a00)
  | 37 => some (.native 0x2c00)
  | 39 => some (.native 0x5500)
  | 47 => some (.native 0x5700)
  | 48 => some (.native 0x6100)
  | 60 => some (.native 0x2000)
  | 63 => some (.native 0x5a00)
  | 70 => some (.native 0x5b00)
  | 71 => some (.native 0x5c00)
  | 73 => some (.native 0x5d00)
  | 75 => some (.native 0x5f00)
  | 76 => some (.native 0x6000)
  | 81 => some (.ia32 0x6b00)
  | _ => none

inductive SlotUse where
  | native | ia32 | reserved | software | notStart
  deriving DecidableEq, Repr

-- Classify each 256-byte-aligned offset in the 32-KiB IVT.
-- The vectors below 0x5000 are 1024 bytes apart.
def sdmSlotUse (offset : Nat) : SlotUse :=
  if offset ∈ [0x0000, 0x0400, 0x0800, 0x0c00, 0x1000, 0x1400, 0x1800, 0x1c00,
    0x2000, 0x2400, 0x2800, 0x2c00, 0x3000, 0x3400, 0x5000, 0x5100, 0x5200,
    0x5300, 0x5400, 0x5500, 0x5600, 0x5700, 0x5900, 0x5a00, 0x5b00, 0x5c00,
    0x5d00, 0x5e00, 0x5f00, 0x6000, 0x6100] then .native
  else if offset ∈ [0x6900, 0x6a00, 0x6b00] then .ia32
  else if offset == 0x5800 then .software
  else if offset ∈ [0x3800, 0x3c00, 0x4000, 0x4400, 0x4800, 0x4c00] ||
      (offset % 0x100 == 0 &&
       ((0x6200 ≤ offset && offset ≤ 0x6800) ||
        (0x6c00 ≤ offset && offset ≤ 0x7f00))) then .reserved
  else .notStart

def architectedOffset (priority : Nat) : Option Nat :=
  match sdmByPriority priority with
  | some (.native offset) | some (.ia32 offset) => some offset
  | _ => none

theorem everyArchitectedPriority (priority : Fin 84) :
    sdmByPriority (priority.val + 1) ≠ none := by
  decide +revert

theorem assignedPrioritiesUseNamedSlots (priority : Fin 84) :
    (match sdmByPriority (priority.val + 1) with
    | some (.native offset) => sdmSlotUse offset == .native
    | some (.ia32 offset) => sdmSlotUse offset == .ia32
    | some .pal => true
    | none => false) = true := by
  decide +revert

end IA64ExceptionEntry
