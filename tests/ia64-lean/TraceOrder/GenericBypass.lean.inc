/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace TraceOrder.GenericBypass

open Forward
open Lowering (Mask stLd guestDefault defaultLoad acquire)

theorem defaultAllowsBypass (targetDefault : Mask) :
    (GenericBarrier.cRequested targetDefault defaultLoad).getD 0 &&& stLd = 0 := by
  dsimp only [GenericBarrier.cRequested, guestDefault, defaultLoad, stLd, Lowering.sc]
  split <;> simp only [Option.getD] <;> bv_decide

-- Both the inline generic TCG emitter and the ordinary softmmu helper
-- request LD_LD | ST_LD and intersect it with guest_default_memory_order.
-- The target-default mask is an input, independent of any target backend.
def cHelperRequired (targetDefault : Mask) : Mask :=
  (defaultLoad &&& guestDefault) &&& ~~~targetDefault

theorem helperAllowsBypass (targetDefault : Mask) : cHelperRequired targetDefault &&& stLd = 0 := by
  unfold cHelperRequired guestDefault defaultLoad stLd
  bv_decide

theorem acquireAllowsBypass : acquire &&& stLd = 0 := by decide

variable {Event Cpu Loc Unit : Type}
variable {x : Execution Event Cpu Loc} {v : Visibility Event Cpu} {m : Image Event Unit}

theorem privateBeforePublication (execution : Forward.IRExecution x v m ordered)
    (owner remote : Cpu) (store read : Event) (unit : Unit)
    (different : owner ≠ remote) (storeOwn : Own x m owner store unit)
    (pending : v.localTime read < v.remoteTime owner store) :
    ¬Buffered x v m remote store read unit ∧ ¬PublishedBefore x v m remote store read unit := by
  constructor
  · intro buffered
    exact different (Option.some.inj (storeOwn.1.symm.trans buffered.1.1))
  · intro observed
    have remoteLater := execution.publisherFirst owner remote store different storeOwn.2.1 storeOwn.1
    exact (Nat.lt_asymm (Nat.lt_trans pending remoteLater)) observed.2

theorem witness :
    IRValue (ForwardExamples.branchGraph false) ForwardExamples.clock
      (ForwardExamples.branchImage false) 0 3 1 1 :=
  ForwardExamples.scratchForwards

def Contract : Prop :=
  (∀ targetDefault : Mask, (GenericBarrier.cRequested targetDefault defaultLoad).getD 0 &&& stLd = 0 ∧
    cHelperRequired targetDefault &&& stLd = 0) ∧
  acquire &&& stLd = 0 ∧
  (∀ {Event Cpu Loc Unit : Type}
    (x : Execution Event Cpu Loc) (v : Visibility Event Cpu) (m : Image Event Unit)
    (owner : Cpu) (read : Event) (unit : Unit) (value : Nat),
    LocalOrder x v m → Reader x m owner read unit → IRValue x v m owner read unit value →
      GuestValue x v m owner read unit value) ∧
  (∀ {Event Cpu Loc Unit : Type}
    (x : Execution Event Cpu Loc) (v : Visibility Event Cpu) (m : Image Event Unit)
    (ordered : Edge Event) (owner remote : Cpu) (store read : Event) (unit : Unit),
    Forward.IRExecution x v m ordered → owner ≠ remote → Own x m owner store unit →
    v.localTime read < v.remoteTime owner store →
      ¬Buffered x v m remote store read unit ∧ ¬PublishedBefore x v m remote store read unit) ∧
  IRValue (ForwardExamples.branchGraph false) ForwardExamples.clock
    (ForwardExamples.branchImage false) 0 3 1 1

theorem contract : Contract :=
  ⟨fun targetDefault => ⟨defaultAllowsBypass targetDefault, helperAllowsBypass targetDefault⟩,
   acquireAllowsBypass, fun _ _ _ _ _ _ _ => readValueRefines,
   fun _ _ _ _ owner remote store read unit execution => privateBeforePublication execution owner remote store read unit,
   witness⟩

end TraceOrder.GenericBypass
