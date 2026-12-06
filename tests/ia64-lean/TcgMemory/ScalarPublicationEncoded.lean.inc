/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.ScalarPublication

def explicitMB (mask : BitVec 8) : List Op :=
  if mask = 0 then [] else [.mb 0 mask]

def sourceMemoryOps (p : Encoded.Plan) (o : Options) : List Op :=
  match p.scalar with
  | .load l => if l.target = 0 then [] else qemuLd l.width o ++ explicitMB p.explicitAfter
  | .store s => explicitMB p.explicitBefore ++ qemuSt s.width o

def expectedMemoryOps (p : Encoded.Plan) (o : Options) : List Op :=
  match p.scalar with
  | .load l => if l.target = 0 then [] else
      scalarPlan true l.width o ++ (if l.acquire then [.mb 0 0x15] else [])
  | .store s => (if s.release then [.mb 0 0x2c] else []) ++ scalarPlan false s.width o

theorem architecturalMemoryOps (s : Encoded.SlotInput) (tag : Encoded.Tag) (o : Options) :
    sourceMemoryOps (Encoded.architecturalPlan s tag) o =
      expectedMemoryOps (Encoded.architecturalPlan s tag) o := by
  have ld (w : Width) := (genericPublication w o).1
  have st (w : Width) := (genericPublication w o).2
  have acquire (b : Bool) : explicitMB (if b then 0x15 else 0) =
      (if b then [.mb 0 0x15] else []) := by cases b <;> rfl
  have release (b : Bool) : explicitMB (if b then 0x2c else 0) =
      (if b then [.mb 0 0x2c] else []) := by cases b <;> rfl
  cases tag <;>
    simp [sourceMemoryOps, expectedMemoryOps, Encoded.architecturalPlan,
      Encoded.isStore, Encoded.isRelease, ld, st, acquire, release, explicitMB]
  all_goals repeat first | split <;> simp_all | rfl

def emittedMemoryOps (s : Encoded.SlotInput) (o : Options) : Option (List Op) :=
  let controls := {o with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}
  (Encoded.sourcePlan s).map (fun p => sourceMemoryOps p controls)

def referenceMemoryOps (s : Encoded.SlotInput) (o : Options) : Option (List Op) :=
  let controls := {o with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}
  (Encoded.guestPlan s).map (fun p => expectedMemoryOps p controls)

-- The typed low-level memory and barrier subsequence of the ordinary
-- selected access, including its generic plugin and byte-swap operations.
theorem memoryOpsFromEncoding (s : Encoded.SlotInput) (o : Options) :
    emittedMemoryOps s o = referenceMemoryOps s o := by
  unfold emittedMemoryOps referenceMemoryOps
  rw [Encoded.rawPlanMatches]
  cases selected : Encoded.guestPlan s with
  | none => rfl
  | some p =>
      have picked : Encoded.tags.findSome? (Encoded.architecturalCandidate s) = some p :=
        (Option.filter_eq_some.mp selected).1
      obtain ⟨tag, _, recognized⟩ := List.exists_of_findSome?_eq_some picked
      unfold Encoded.architecturalCandidate at recognized
      split at recognized
      · injection recognized with eq
        subst p
        exact congrArg some (architecturalMemoryOps s tag _)
      · contradiction

end TcgMemory.ScalarPublication
