/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace TraceOrder.GenericBarrier

open Lowering (Mask allPairs sc guestDefault acquire release fence defaultLoad defaultStore)
open Barrier (Boundary Outline Observation unionMasks observeUntil observable)

inductive Condition where
  | knownFalse | knownTrue | dynamic

/-- The condition is the result of common TCG constant folding. -/
inductive RawOp (Point : Type) where
  | mb (mask : Mask)
  | boundary (kind : Boundary) (point : Point)
  | conditional (value : Condition) (point : Point)
  | pure

def project : RawOp Point → Barrier.Op Point
  | .mb mask => .barrier mask
  | .boundary kind point => .boundary kind point
  | .conditional .knownFalse _ => .pure
  | .conditional .knownTrue point | .conditional .dynamic point => .boundary .branch point
  | .pure => .pure

/-- The optional mask represents the first surviving barrier in the
    current block or interval between memory operations or calls. -/
def cOptimizeFrom (prev : Option Mask) : List (RawOp Point) → Outline Point
  | [] => ⟨prev, []⟩
  | .mb mask :: rest =>
      cOptimizeFrom (some (match prev with | none => mask | some old => old ||| mask)) rest
  | .pure :: rest | .conditional .knownFalse _ :: rest => cOptimizeFrom prev rest
  | .boundary kind point :: rest =>
      let after := cOptimizeFrom none rest
      ⟨prev, (kind, point, after.leading) :: after.remaining⟩
  | .conditional .knownTrue point :: rest | .conditional .dynamic point :: rest =>
      let after := cOptimizeFrom none rest
      ⟨prev, (.branch, point, after.leading) :: after.remaining⟩

def cOptimize (ops : List (RawOp Point)) : Outline Point := cOptimizeFrom none ops

theorem optimizerProjection (ops : List (RawOp Point)) (prev : Option Mask) :
    cOptimizeFrom prev ops = Barrier.coalesceFrom prev (ops.map project) := by
  induction ops generalizing prev with
  | nil => rfl
  | cons op rest ih =>
    cases op with
    | pure => exact ih prev
    | mb mask => cases prev <;> simp [cOptimizeFrom, project, Barrier.coalesceFrom, unionMasks, ih]
    | boundary kind point => simp [cOptimizeFrom, project, Barrier.coalesceFrom, ih]
    | conditional value point => cases value <;>
        simp [cOptimizeFrom, project, Barrier.coalesceFrom, ih]

theorem barriersAndCuts (ops : List (RawOp Point)) :
    cOptimize ops = observable (ops.map project) := by
  rw [cOptimize, optimizerProjection]
  exact Barrier.coalesce_matches _

theorem stopPreserved (stops : Boundary → Point → Bool) (ops : List (RawOp Point)) :
    observeUntil stops (cOptimize ops) = observeUntil stops (observable (ops.map project)) := by
  rw [barriersAndCuts]

theorem removedBranch (before after : Mask) (point : Point) :
    (cOptimize [.mb before, .conditional .knownFalse point, .mb after]).leading = some (before ||| after) :=
  rfl

theorem retainedBranch (before after : Mask) (point : Point) :
    (cOptimize [.mb before, .conditional .dynamic point, .mb after]).remaining =
      [(.branch, point, some after)] := rfl

def cRequested (targetDefault desired : Mask) : Option Mask :=
  let filtered := (desired &&& guestDefault) &&& ~~~targetDefault
  if filtered = 0 then none else some (filtered ||| sc)

theorem requestPublication (targetDefault desired : Mask) :
    cRequested targetDefault desired = Barrier.defaultBarrier targetDefault desired := rfl

theorem requestCoverage (targetDefault desired : Mask) :
    ((cRequested targetDefault desired).getD 0 ||| targetDefault) &&&
      (desired &&& guestDefault) = desired &&& guestDefault :=
  Barrier.defaultCoverage targetDefault desired

def cFence (mask : Mask) : RawOp Point := .mb mask

def requestedOps (targetDefault mask : Mask) : List (RawOp Point) :=
  match cRequested targetDefault mask with | some mf => [cFence mf] | none => []

def cLoad (targetDefault : Mask) (acq : Bool) (point : Point) : List (RawOp Point) :=
  requestedOps targetDefault defaultLoad ++ [.boundary .load point] ++
    if acq then [cFence acquire] else []

def cStore (targetDefault : Mask) (rel : Bool) (point : Point) : List (RawOp Point) :=
  (if rel then [cFence release] else []) ++ requestedOps targetDefault defaultStore ++ [.boundary .store point]

theorem rawLoad (targetDefault : Mask) (acq : Bool) (point : Point) :
    (cLoad targetDefault acq point).map project = Barrier.loadOps targetDefault acq point := by
  unfold cLoad Barrier.loadOps requestedOps
  rw [requestPublication]
  cases (Barrier.defaultBarrier targetDefault defaultLoad) <;> cases acq <;> rfl

theorem rawStore (targetDefault : Mask) (rel : Bool) (point : Point) :
    (cStore targetDefault rel point).map project = Barrier.storeOps targetDefault rel point := by
  unfold cStore Barrier.storeOps requestedOps
  rw [requestPublication]
  cases (Barrier.defaultBarrier targetDefault defaultStore) <;> cases rel <;> rfl

theorem loadPlacement (targetDefault : Mask) (acq : Bool) (point : Point) :
    cOptimize (cLoad targetDefault acq point) =
      ⟨Barrier.defaultBarrier targetDefault defaultLoad,
        [(.load, point, if acq then some acquire else none)]⟩ := by
  rw [barriersAndCuts, rawLoad, ← Barrier.coalesce_matches]
  exact Barrier.loadBeforeAfter targetDefault acq point

theorem storePlacement (targetDefault : Mask) (rel : Bool) (point : Point) :
    cOptimize (cStore targetDefault rel point) =
      ⟨unionMasks (if rel then some release else none) (Barrier.defaultBarrier targetDefault defaultStore),
        [(.store, point, none)]⟩ := by
  rw [barriersAndCuts, rawStore, ← Barrier.coalesce_matches]
  exact Barrier.storeBeforeAfter targetDefault rel point

theorem noAcquireAfterFault (cpuOrder : Mask) (point : Point) (stops : Boundary → Point → Bool)
    (stopped : stops .load point = true) :
    observeUntil stops (cOptimize (cLoad cpuOrder true point)) =
      (match Barrier.defaultBarrier cpuOrder defaultLoad with
        | some mask => [.barrier mask]
        | none => []) ++ [.boundary .load point] := by
  rw [loadPlacement]
  simp [observeUntil, Barrier.beforeStop, stopped]
  cases Barrier.defaultBarrier cpuOrder defaultLoad <;> rfl

def cMemOp (descriptor : BitVec 32) (hostBig guestBig : Bool) : BitVec 32 :=
  if descriptor &&& 7#32 = 0 then descriptor &&& ~~~0x10#32
  else (descriptor &&& ~~~0x10#32) |||
    (if guestBig then if hostBig then 0 else 0x10 else if hostBig then 0x10 else 0)

theorem descriptorPublication (descriptor : BitVec 32) (hostBig guestBig : Bool) :
    (cMemOp descriptor hostBig guestBig &&& ~~~0x10#32) = descriptor &&& ~~~0x10#32 ∧
      (cMemOp descriptor hostBig guestBig).getLsbD 4 =
        (decide (descriptor.extractLsb' 0 3 ≠ 0#3) && (hostBig ^^ guestBig)) := by
  unfold cMemOp
  bv_decide

def cIndex (descriptor : BitVec 27) (mmu : BitVec 5) : BitVec 32 :=
  (descriptor.zeroExtend 32 <<< 5#32) ||| mmu.zeroExtend 32

theorem indexPublication (descriptor : BitVec 27) (mmu : BitVec 5) :
    cIndex descriptor mmu = descriptor ++ mmu := by
  unfold cIndex
  bv_decide

def Contract : Prop :=
  (∀ (descriptor : BitVec 32) (hostBig guestBig : Bool),
    (cMemOp descriptor hostBig guestBig &&& ~~~0x10#32) = descriptor &&& ~~~0x10#32 ∧
      (cMemOp descriptor hostBig guestBig).getLsbD 4 =
        (decide (descriptor.extractLsb' 0 3 ≠ 0#3) && (hostBig ^^ guestBig))) ∧
  (∀ (descriptor : BitVec 27) (mmu : BitVec 5), cIndex descriptor mmu = descriptor ++ mmu) ∧
  (fence &&& allPairs = allPairs ∧ acquire &&& allPairs = 0x05 ∧ release &&& allPairs = 0x0c) ∧
  (∀ implicit desired : Mask, ((cRequested implicit desired).getD 0 ||| implicit) &&&
    (desired &&& guestDefault) = desired &&& guestDefault) ∧
  (∀ {Point : Type} (implicit : Mask) (acq rel : Bool) (point : Point),
    (cLoad implicit acq point).map project = Barrier.loadOps implicit acq point ∧
    (cStore implicit rel point).map project = Barrier.storeOps implicit rel point) ∧
  (∀ {Point : Type} (ops : List (RawOp Point)) (stops : Boundary → Point → Bool),
    cOptimize ops = observable (ops.map project) ∧
    observeUntil stops (cOptimize ops) = observeUntil stops (observable (ops.map project))) ∧
  (∀ {Point : Type} (implicit : Mask) (point : Point) (stops : Boundary → Point → Bool),
    stops .load point = true → observeUntil stops (cOptimize (cLoad implicit true point)) =
      (match Barrier.defaultBarrier implicit defaultLoad with
        | some mask => [.barrier mask]
        | none => []) ++ [.boundary .load point])

theorem contract : Contract :=
  ⟨descriptorPublication, indexPublication, Barrier.explicitPairs, requestCoverage,
    fun implicit acq rel point => ⟨rawLoad implicit acq point, rawStore implicit rel point⟩,
    fun ops stops => ⟨barriersAndCuts ops, stopPreserved stops ops⟩, noAcquireAfterFault⟩

end TraceOrder.GenericBarrier
