/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64ExceptionEntry

open IA64Add
set_option maxRecDepth 4096
set_option maxHeartbeats 1000000

namespace SDM

-- Vol. 2 §4.3: the memory-attribute bit and region bits are separate
-- from the zero-extended physical and sign-extended virtual payloads.
def paImplemented (model : AddressModel) (address : Word) : Bool :=
  match model with
  | .merced => address.extractLsb' 44 19 == 0
  | _ => address.extractLsb' 50 13 == 0

def vaImplemented (model : AddressModel) (address : Word) : Bool :=
  match model with
  | .merced => address.extractLsb' 51 10 == (if address.getLsbD 50 then 1023 else 0)
  | _ => true

-- Vol. 2 §5.3, Tables 8-2 and 8-3, and §8.3, Lower-Privilege
-- Transfer Trap vector. Concurrent Single Step contributes its ISR bit.
def uiCode (psr : Word) : Word := 16 ||| if psr.getLsbD 40 then 8 else 0

def unimplementedEntry (before : Before) (bundle : Word) (slot : IA64Slot.Slot) :
    Observation :=
  let next := IA64Slot.SDM.successor bundle slot false
  let collect := collecting before.psr
  let saved := if collect then
      ⟨next.bundle, withRestartSlot before.psr (next.slot.setWidth 2), bundle, false⟩
    else before.saved
  ⟨before.iva + 0x5e00, interruptionPsr before.psr before.dcr,
    (illegalIsr (slot.number.setWidth 2) (!collect || before.icInFlight) ||| uiCode before.psr) |||
      (if before.cfle then 1#64 <<< 38 else 0),
    if before.icInFlight then none else some saved, false, true⟩

end SDM

private theorem paField44 (address : BitVec 64) :
    (address &&& 0x7ffff00000000000#64 == 0) = (address.extractLsb' 44 19 == 0) := by
  bv_decide

private theorem paField50 (address : BitVec 64) :
    (address &&& 0x7ffc000000000000#64 == 0) = (address.extractLsb' 50 13 == 0) := by
  bv_decide

private theorem cPa44 (address : Word) :
    (address &&& cPaUnimplementedMask 44 == 0) = (address.extractLsb' 44 19 == 0) := by
  rw [show cPaUnimplementedMask 44 = 0x7ffff00000000000 by native_decide]
  exact paField44 address

private theorem cPa50 (address : Word) :
    (address &&& cPaUnimplementedMask 50 == 0) = (address.extractLsb' 50 13 == 0) := by
  rw [show cPaUnimplementedMask 50 = 0x7ffc000000000000 by native_decide]
  exact paField50 address

theorem paImplementedMatches (model : AddressModel) (address : Word) :
    cPaImplemented model address = SDM.paImplemented model address := by
  cases model <;> first | exact cPa50 address | exact cPa44 address

theorem vaImplementedMatches (model : AddressModel) (address : Word) :
    cVaImplemented model address = SDM.vaImplemented model address := by
  cases model <;> simp [cVaImplemented, cAddressLimits, SDM.vaImplemented] <;> bv_decide

theorem sequentialUiPacket (before : Before) (control : IA64Slot.State) (bundle : Word)
    (slot : IA64Slot.Slot) (va pa : Bool)
    (unimplemented : (if control.psr.getLsbD 36 then va else pa) = false)
    (bundleAligned : bundle &&& 15 = 0) :
    let call := IA64Slot.SDM.trapPayload control bundle slot false
    let next := IA64Slot.SDM.successor bundle slot false
    let live := { before with
      psr := SDM.withRestartSlot before.psr (next.slot.setWidth 2)
      isr := SDM.uiCode control.psr
      lastSuccessfulBundle := SDM.stepHistory control.psr before.lastSuccessfulBundle bundle
      nativeCompletionTrap := true }
    cCompletion before call va pa =
      some (live, cRaiseWithCode cUiNumber ⟨next.bundle, slot.number.setWidth 32, bundle⟩) := by
  have align : bundle &&& ~~~15#64 = bundle := by bv_decide
  have mode : (control.psr &&& 68719476736#64 = 0) =
      (control.psr.getLsbD 36 = false) := by
    generalize control.psr = psr
    bv_decide
  have ss : (control.psr &&& 1099511627776#64 = 0) =
      (control.psr.getLsbD 40 = false) := by
    generalize control.psr = psr
    bv_decide
  have ic : (control.psr &&& 8192#64 = 0) = (SDM.collecting control.psr = false) := by
    unfold SDM.collecting
    generalize control.psr = psr
    bv_decide
  cases va <;> cases pa <;> cases it : control.psr.getLsbD 36 <;>
    cases step : control.psr.getLsbD 40 <;> cases slot <;>
    simp [it] at unimplemented <;>
    simp [cCompletion, IA64Slot.SDM.trapPayload, IA64Slot.SDM.successor,
      IA64Slot.SDM.completionSlot, IA64Slot.Slot.number, cUiNumber, SDM.uiCode, SDM.stepHistory,
      raise_packet_with_code,
      mode, ss, it, step, ic, align] <;>
    (try simp only [ic, ss, align]) <;>
    unfold SDM.withRestartSlot SDM.collecting <;>
    generalize before.psr = livePsr <;>
    generalize control.psr = issuingPsr at * <;>
    generalize before.lastSuccessfulBundle = previous <;>
    bv_decide

private theorem deliveredUiVector (before : Before) (bundle history : Word)
    (slot : IA64Slot.Slot) (bundleAligned : bundle &&& 15 = 0)
    (ivaAligned : before.iva &&& 0x7fff = 0) (completeFrame : before.cfle = false) :
    let next := IA64Slot.SDM.successor bundle slot false
    let live := { before with
      psr := SDM.withRestartSlot before.psr (next.slot.setWidth 2)
      isr := SDM.uiCode before.psr
      lastSuccessfulBundle := history
      nativeCompletionTrap := true }
    cUiVector live (cRaiseWithCode cUiNumber ⟨next.bundle, slot.number.setWidth 32, bundle⟩) =
      SDM.unimplementedEntry before bundle slot := by
  have slotValid : slot.number.setWidth 32 < 3 := by cases slot <;> decide
  have nextAligned : (IA64Slot.SDM.successor bundle slot false).bundle &&& 15 = 0 := by
    cases slot <;> simp [IA64Slot.SDM.successor] <;> bv_decide
  have collect (n : BitVec 2) :
      SDM.collecting (SDM.withRestartSlot before.psr n) = SDM.collecting before.psr := by
    unfold SDM.collecting SDM.withRestartSlot
    generalize before.psr = psr
    bv_decide
  have handler (n : BitVec 2) :
      SDM.interruptionPsr (SDM.withRestartSlot before.psr n) before.dcr =
        SDM.interruptionPsr before.psr before.dcr := by
    unfold SDM.interruptionPsr SDM.withRestartSlot
    generalize before.psr = psr
    generalize before.dcr = dcr
    bv_decide
  have vector : ((before.iva &&& 18446744073709518848#64) ||| 24064#64) =
      before.iva + 24064#64 := by
    generalize before.iva = iva at ivaAligned ⊢
    bv_decide
  simp only [cUiVector, cStepVector, SDM.unimplementedEntry, observe, raise_packet_with_code]
  rw [collect_matches, collect, handlerPsr_matches, handler, iip_matches _ nextAligned,
    isr_matches _ _ _ slotValid]
  cases slot <;> simp [IA64Slot.Slot.number, vector, completeFrame] <;> exact BitVec.or_comm _ _

def sequentialUiObservation (cfg : Before) (boundary : Boundary α) (va pa : Bool) :
    Option (IA64Tcg.State α × Bool × Observation) :=
  match boundary with
  | .native completed executed call =>
    let before := beforeFromBoundary cfg completed
    (cCompletion before call va pa).bind fun (live, pending) =>
      if pending.exceptionIndex = cUiNumber ∧ before.psr.getLsbD 34 = false ∧
          before.ia32Transition = false then
        some (completed.data, executed, cUiVector live pending)
      else none
  | _ => none

theorem sequentialUiObserved (cfg : Before) (completed : Joined α) (executed : Bool)
    (bundle : Word) (slot : IA64Slot.Slot) (va pa : Bool)
    (unimplemented : (if completed.control.psr.getLsbD 36 then va else pa) = false)
    (native : nativeOrdinary (beforeFromBoundary cfg completed))
    (bundleAligned : bundle &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0)
    (completeFrame : cfg.cfle = false) :
    sequentialUiObservation cfg
      (.native completed executed (IA64Slot.SDM.trapPayload completed.control bundle slot false)) va pa =
      some (completed.data, executed,
        SDM.unimplementedEntry (beforeFromBoundary cfg completed) bundle slot) := by
  dsimp only [sequentialUiObservation]
  rw [sequentialUiPacket _ _ _ _ _ _ unimplemented bundleAligned]
  dsimp only [Option.bind]
  have code : (cRaiseWithCode cUiNumber
      ⟨(IA64Slot.SDM.successor bundle slot false).bundle, slot.number.setWidth 32, bundle⟩).exceptionIndex =
      cUiNumber := by simp [raise_packet_with_code]
  rw [if_pos ⟨code, native.1, native.2.1⟩]
  exact congrArg (fun result => some (completed.data, executed, result))
    (deliveredUiVector (beforeFromBoundary cfg completed) bundle _ slot bundleAligned ivaAligned completeFrame)

open FullDecodeSpec FullDecodeImplementation IA64OptimizedSlot

theorem optimizedAluSequentialUi [DecidableEq Temp]
    (ordinary branchless : ScalarRun Temp) (tag : IA64Alu.Opcode) (low high ip : Word)
    (index : BitVec 2) (state completed : Joined α) (facts : IA64Tcg.Facts)
    (ctx : Context) (regs : IA64Tcg.Reg → Temp) (extract : Option (BitVec 6)) (cfg : Before)
    (model : AddressModel)
    (executed : Bool) (request : IA64Slot.NativeRequest)
    (encoding : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (IA64Alu.format tag) low high index)
    (sound : IA64Tcg.Sound state.data (IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index)) facts)
    (entry : EntryFacts state (IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index))
      {ctx with stopAfter := cStop (templateBits low) index})
    (normal :
      let i := IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index)
      ¬ (IA64Alu.fastGuard i facts ∧ IA64Alu.conditionalFast tag = true) →
      IA64Tcg.prepareProjected state.data i facts = .execute → OrdinaryRun ordinary state.data i tag regs)
    (fast :
      let i := IA64Alu.emittedRecord (IA64Alu.decode tag low high ip index)
      IA64Alu.fastGuard i facts → IA64Alu.conditionalFast tag = true →
      BranchlessRun branchless state.data i tag extract)
    (issued : optimizedBundle ordinary branchless tag low high ip index state facts ctx regs =
      .native completed executed request)
    (addressFacts :
      let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
      let target := (IA64Slot.SDM.successor ip (realSlot i.ri) false).bundle
      ctx.vaImplemented = cVaImplemented model target ∧ ctx.paImplemented = cPaImplemented model target)
    (unimplemented :
      let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
      let target := (IA64Slot.SDM.successor ip (realSlot i.ri) false).bundle
      (if completed.control.psr.getLsbD 36 then SDM.vaImplemented model target
        else SDM.paImplemented model target) = false)
    (sourceImplemented : (if completed.control.psr.getLsbD 36 then SDM.vaImplemented model ip
      else SDM.paImplemented model ip) = true)
    (native : nativeOrdinary (beforeFromBoundary cfg completed))
    (bundleAligned : ip &&& 15 = 0) (ivaAligned : cfg.iva &&& 0x7fff = 0)
    (completeFrame : cfg.cfle = false) :
    let i := IA64Alu.sdmRecord tag (slotBits low high index) ip index
    realSlot i.ri = .third ∧
    (∃ inputs, OperandChoice state.data i inputs ∧
      IA64Alu.sdmBundleStep tag low high ip index state inputs ctx = .native completed executed request) ∧
    sequentialUiObservation cfg
      (optimizedBundle ordinary branchless tag low high ip index state facts ctx regs)
      ctx.vaImplemented ctx.paImplemented =
      some (completed.data, executed,
        SDM.unimplementedEntry (beforeFromBoundary cfg completed) ip (realSlot i.ri)) := by
  have present : IA64Alu.selected tag low high ip index :=
    (IA64Alu.decodeComplete tag low high ip index).2.mpr encoding
  have last : realSlot (IA64Alu.sdmRecord tag (slotBits low high index) ip index).ri = .third := by
    cases slot : realSlot (IA64Alu.sdmRecord tag (slotBits low high index) ip index).ri <;>
      first
      | rfl
      | have bad : (if completed.control.psr.getLsbD 36 then SDM.vaImplemented model ip
                      else SDM.paImplemented model ip) = false := by
          simpa only [slot, IA64Slot.SDM.successor, Bool.false_eq_true, if_false] using unimplemented
        rw [sourceImplemented] at bad
        contradiction
  obtain ⟨inputs, operands, related⟩ := optimizedBundleRefines ordinary branchless tag low high ip index
    state facts ctx regs extract present sound entry normal fast
  have reference := related.symm.trans issued
  refine ⟨last, ⟨inputs, operands, reference⟩, ?_⟩
  rw [issued]
  unfold IA64Alu.sdmBundleStep at reference
  rw [reference_request _ _ _ _ _ _ _ reference]
  have va := addressFacts.1.trans (vaImplementedMatches model _)
  have pa := addressFacts.2.trans (paImplementedMatches model _)
  exact sequentialUiObserved cfg completed executed ip _ _ _
    (by simpa only [va, pa] using unimplemented)
    native bundleAligned ivaAligned completeFrame

end IA64ExceptionEntry
