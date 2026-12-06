/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TraceOrder.Barrier

open Lowering (Mask allPairs sc guestDefault acquire release fence defaultLoad defaultStore)

inductive Boundary where
  | load | store | call | branch | label | exit
  deriving DecidableEq

/-- An observation point may carry an arbitrary identity, such as the
    issuing guest slot and its exception/restart record. It is opaque
    to common TCG barrier coalescing. -/
inductive Op (Point : Type) where
  | barrier (mask : Mask)
  | boundary (kind : Boundary) (point : Point)
  | pure

structure Outline (Point : Type) where
  leading : Option Mask
  remaining : List (Boundary × Point × Option Mask)

def unionMasks : Option Mask → Option Mask → Option Mask
  | none, y => y
  | x, none => x
  | some x, some y => some (x ||| y)

private theorem unionMasksAssoc (a b c : Option Mask) :
    unionMasks (unionMasks a b) c = unionMasks a (unionMasks b c) := by
  cases a <;> cases b <;> cases c <;> simp [unionMasks, BitVec.or_assoc]

-- Source projection. prev_mb starts empty, points to the first barrier
-- until a reset, and receives the OR of later masks in that interval.
def coalesceFrom (pending : Option Mask) : List (Op Point) → Outline Point
  | [] => ⟨pending, []⟩
  | .barrier mask :: rest => coalesceFrom (unionMasks pending (some mask)) rest
  | .pure :: rest => coalesceFrom pending rest
  | .boundary kind point :: rest =>
    let tail := coalesceFrom none rest
    ⟨pending, (kind, point, tail.leading) :: tail.remaining⟩

def coalesce (ops : List (Op Point)) : Outline Point := coalesceFrom none ops

-- Independent description of the required observations. Every boundary
-- retains its payload and position among boundaries. Each interval
-- contributes exactly the union of all of its original mask bits.
def observable : List (Op Point) → Outline Point
  | [] => ⟨none, []⟩
  | .barrier mask :: rest =>
    let tail := observable rest
    ⟨unionMasks (some mask) tail.leading, tail.remaining⟩
  | .pure :: rest => observable rest
  | .boundary kind point :: rest =>
    let tail := observable rest
    ⟨none, (kind, point, tail.leading) :: tail.remaining⟩

private theorem coalesceFrom_matches (ops : List (Op Point)) (pending : Option Mask) :
    coalesceFrom pending ops =
      ⟨unionMasks pending (observable ops).leading, (observable ops).remaining⟩ := by
  induction ops generalizing pending with
  | nil => cases pending <;> rfl
  | cons op rest ih =>
    cases op with
    | pure => exact ih pending
    | boundary kind point =>
      simp only [coalesceFrom, observable, ih, unionMasks]
      cases pending <;> rfl
    | barrier mask =>
      simp only [coalesceFrom, observable, ih, unionMasksAssoc]

theorem coalesce_matches {Point : Type} (ops : List (Op Point)) :
    coalesce ops = observable ops := by
  rw [coalesce, coalesceFrom_matches]
  obtain ⟨leading, _⟩ := observable ops
  cases leading <;> rfl

-- Include a cut in the trace, then stop on its fault/exit predicate.
-- The trailing mask is observable only after its preceding cut returns.
inductive Observation (Point : Type) where
  | barrier (mask : Mask)
  | boundary (kind : Boundary) (point : Point)

private def maskEvent (mask : Option Mask) : List (Observation Point) :=
  match mask with | none => [] | some m => [.barrier m]

def beforeStop (stops : Boundary → Point → Bool) :
    List (Boundary × Point × Option Mask) → List (Observation Point)
  | [] => []
  | (kind, point, mask) :: rest =>
    .boundary kind point :: (if stops kind point then [] else maskEvent mask ++ beforeStop stops rest)

def observeUntil (stops : Boundary → Point → Bool) (view : Outline Point) :
    List (Observation Point) :=
  maskEvent view.leading ++ beforeStop stops view.remaining

theorem stopPreserved {Point : Type} (stops : Boundary → Point → Bool) (ops : List (Op Point)) :
    observeUntil stops (coalesce ops) = observeUntil stops (observable ops) := by
  rw [coalesce_matches]

theorem noBarrierAfterStop {Point : Type} (stops : Boundary → Point → Bool)
    (kind : Boundary) (point : Point) (after : List (Op Point)) (stop : stops kind point = true) :
    observeUntil stops (coalesce (.boundary kind point :: after)) = [.boundary kind point] := by
  simp [coalesce, coalesceFrom, observeUntil, beforeStop, maskEvent, stop]

def defaultBarrier (implicit requested : Mask) : Option Mask :=
  let missing := requested &&& guestDefault &&& ~~~implicit
  if missing = 0 then none else some (missing ||| sc)

/-- Mask filtering may omit an edge only when the source configuration
    already supplies it or the IA-64 default contract never requested it. -/
theorem defaultCoverage (implicit requested : Mask) :
    ((defaultBarrier implicit requested).getD 0 ||| implicit) &&&
      (requested &&& guestDefault) = requested &&& guestDefault := by
  dsimp only [defaultBarrier]
  split <;> simp only [Option.getD] <;> bv_decide

def emitOptional (m : Option Mask) : List (Op Point) :=
  match m with | none => [] | some mask => [.barrier mask]

def loadOps (implicit : Mask) (isAcquire : Bool) (point : Point) : List (Op Point) :=
  emitOptional (defaultBarrier implicit defaultLoad) ++ [.boundary .load point] ++
    if isAcquire then [.barrier acquire] else []

def storeOps (implicit : Mask) (isRelease : Bool) (point : Point) : List (Op Point) :=
  (if isRelease then [.barrier release] else []) ++
    emitOptional (defaultBarrier implicit defaultStore) ++ [.boundary .store point]

theorem loadBeforeAfter {Point : Type} (implicit : Mask) (isAcquire : Bool) (point : Point) :
    coalesce (loadOps implicit isAcquire point) =
      ⟨defaultBarrier implicit defaultLoad,
        [(.load, point, if isAcquire then some acquire else none)]⟩ := by
  rw [coalesce_matches]
  unfold loadOps
  cases defaultBarrier implicit defaultLoad <;> cases isAcquire <;> rfl

theorem storeBeforeAfter {Point : Type} (implicit : Mask) (isRelease : Bool) (point : Point) :
    coalesce (storeOps implicit isRelease point) =
      ⟨unionMasks (if isRelease then some release else none) (defaultBarrier implicit defaultStore),
        [(.store, point, none)]⟩ := by
  rw [coalesce_matches]
  unfold storeOps
  cases defaultBarrier implicit defaultStore <;> cases isRelease <;> rfl

-- SDM Vol. 2 §4.4.7. The four ordered pairs for MF and the normal
-- acquire/release masks are checked separately from target defaults.
theorem explicitPairs :
    fence &&& allPairs = allPairs ∧
      acquire &&& allPairs = 0x05 ∧ release &&& allPairs = 0x0c := by
  decide

end TraceOrder.Barrier
