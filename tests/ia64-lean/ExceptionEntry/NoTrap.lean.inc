/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Add

theorem sequentialNoTrapPacket (before : Before) (control : IA64Slot.State) (bundle : Word)
    (slot : IA64Slot.Slot) (va pa : Bool)
    (implemented : (if control.psr.getLsbD 36 then va else pa) = true)
    (stepOff : control.psr.getLsbD 40 = false) :
    cCompletion before (IA64Slot.SDM.trapPayload control bundle slot false) va pa = none := by
  have mode : (control.psr &&& 68719476736#64 = 0) =
      (control.psr.getLsbD 36 = false) := by
    generalize control.psr = psr
    bv_decide
  have stepMask : control.psr &&& 1099511627776#64 = 0#64 := by
    have off := stepOff
    generalize control.psr = psr at off ⊢
    bv_decide
  cases va <;> cases pa <;> cases it : control.psr.getLsbD 36 <;>
    simp [it] at implemented <;>
    simp [cCompletion, IA64Slot.SDM.trapPayload, mode, it] <;>
    simp [stepMask] <;> generalize control.psr = psr at * <;> bv_decide

def continueAfterNativeCheck (cfg : Before) (bundle : Word) (slot : IA64Slot.Slot)
    (va pa stop : Bool) (boundary : Boundary α) : Option (Boundary α) :=
  match boundary with
  | .native completed executed request =>
    let before := beforeFromBoundary cfg completed
    if (cCompletion before request va pa).isNone then
      let next := ((IA64Slot.emitAdvance (some slot.number) bundle slot false).run completed.control).1
      some (.retirement { completed with control := next } executed stop)
    else none
  | _ => none

theorem sequentialCheckReturns (cfg : Before) (completed : Joined α) (executed : Bool)
    (bundle : Word) (slot : IA64Slot.Slot) (va pa stop : Bool)
    (implemented : (if completed.control.psr.getLsbD 36 then va else pa) = true)
    (stepOff : completed.control.psr.getLsbD 40 = false)
    (ip : completed.control.ip = bundle)
    (ri : IA64Slot.SDM.ri completed.control.psr = slot.number) :
    continueAfterNativeCheck cfg bundle slot va pa stop
      (.native completed executed (IA64Slot.SDM.trapPayload completed.control bundle slot false)) =
      some (.retirement { completed with
        control := IA64Slot.SDM.restart completed.control bundle slot false } executed stop) := by
  have sound : IA64Slot.RISound completed.control (some slot.number) := by
    intro n selected
    exact ri.trans (Option.some.inj selected)
  have advance := IA64Slot.emittedAdvance completed.control (some slot.number) bundle slot false sound ip
  simp only [continueAfterNativeCheck, sequentialNoTrapPacket _ _ _ _ _ _ implemented stepOff,
    Option.isNone, if_true, advance]

end IA64ExceptionEntry
