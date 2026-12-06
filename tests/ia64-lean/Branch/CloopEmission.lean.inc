/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Branch.ChainEmission

open IA64GenericTail hiding Word
open IA64GenericBookkeeping hiding Word

def fillSource (reg : Fin 128) : Ref :=
  if reg.val = 0 then .i64 0 else .gr reg

def cFillHelper (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (fill : CloopFill) : List Operation :=
  let wrapper := IA64HelperEmitters.compiled_cloop_fill_st1 host
  let handles := [Ref.fillResult site, .env, .i32 (BitVec.ofNat 32 fill.base.val),
    fillSource fill.source, .i32 fill.mmuIndex, .i32 @FILL_MAX@]
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map operand).toList (wrapper.inputs.map operand) wrapper.metadata

def fillHelper (abi : Abi) (site : Nat) (fill : CloopFill) : List Operation :=
  appendCall abi site [⟨.i64, .fillResult site⟩]
    [⟨.ptr, .env⟩, ⟨.i32, .i32 (BitVec.ofNat 32 fill.base.val)⟩,
     ⟨.i64, fillSource fill.source⟩, ⟨.i32, .i32 fill.mmuIndex⟩, ⟨.i32, .i32 4096⟩]
    ⟨"helper_info_cloop_fill_st1", "helper_cloop_fill_st1",
     "uint64_t (CPUArchState *, uint32_t, uint64_t, uint32_t, uint32_t)", "cloop_fill_st1", 75956, 0⟩

theorem fillHelperPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (fill : CloopFill) : cFillHelper host abi site fill = fillHelper abi site fill := by
  cases host <;> simp only [cFillHelper, callPublication] <;> rfl

def dirtyForFill (base : Fin 128) (known : Bool) : List Op :=
  if base.val < @STACKED_BASE@ || known then [] else
    let bit := base.val - @STACKED_BASE@
    let word : Fin 2 := if bit < 64 then 0 else 1
    let value : TcgValue Nat := .dirty word
    orIR value value (1#64 <<< BitVec.ofNat 64 (bit % 64))

def useFill (x : CompleteInputs) : Bool :=
  x.fill.valid && x.sourceIp + x.displacement == x.selfLoop.bundleIp &&
    x.sourceIp == x.selfLoop.bundleIp

def cCloopBody (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) : CompleteResult :=
  let count : TcgValue Nat := .loopCount site
  let initial := [.ldI64 count .loopCount, .brcondI64 false count 0 10]
  let result : Result :=
    if useFill x then
      let fill := x.fill
      let barrier := if fill.release && (if fill.userOnly then fill.parallel else true)
        then [.mb 0 @RELEASE_MASK@] else []
      let sourceSlot := x.knownRi.getD x.completionSlot
      let request := (cFillHelper host abi (16 * site + 12) fill).map GenericIR.generic
      let target := (cCompleteDirect host abi site {x with knownRi := some sourceSlot}).exit
      let fillCode := barrier ++ cSetRi none fill.storeSlot ++ request ++
        dirtyForFill fill.base fill.dirtyKnown ++ cSetRi none sourceSlot ++
        [.brcondI64 false (.fillResult (16 * site + 12)) 0 10]
      {target with code := fillCode ++ target.code}
    else
      let taken := cCountedTaken host abi site x .ctop
      let decrement := [.addI64 count count (.literal (-1)), .stI64 count .loopCount]
      { taken with code := decrement ++ taken.code }
  let code := initial ++ result.code ++ [.setLabel 10]
  ⟨false, {result with code := code}⟩

def cloopBody (abi : Abi) (site : Nat) (x : CompleteInputs) : CompleteResult :=
  let count : TcgValue Nat := .loopCount site
  let initial := [.ldI64 count .loopCount, .brcondI64 false count 0 10]
  let result : Result :=
    if useFill x then
      let fill := x.fill
      let barrier := if fill.release && (!fill.userOnly || fill.parallel) then [.mb 0 0x2c] else []
      let slot := x.knownRi.getD x.completionSlot
      let target := (completeDirect abi site {x with knownRi := some slot}).exit
      let code := barrier ++ setRi none fill.storeSlot ++
        (fillHelper abi (16 * site + 12) fill).map GenericIR.generic ++
        dirtyForFill fill.base fill.dirtyKnown ++ setRi none slot ++
        (.brcondI64 false (.fillResult (16 * site + 12)) 0 10 :: target.code)
      ⟨target.allocated, code⟩
    else
      let taken := countedTaken abi site x .ctop
      ⟨taken.allocated, .addI64 count count (.literal (-1)) :: .stI64 count .loopCount :: taken.code⟩
  ⟨false, ⟨result.allocated, initial ++ result.code ++ [.setLabel 10]⟩⟩

theorem cloopGeneratorPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : CompleteInputs) : cCloopBody host abi site x = cloopBody abi site x := by
  cases fill : useFill x <;> cases userMode : x.fill.userOnly <;>
    simp [cCloopBody, cloopBody, fill, userMode, fillHelperPublication,
      setRiPublication, directGeneratorPublication, countedTakenPublication, List.append_assoc]

def cCloopSelected (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : CompleteResult :=
  cEnvelope host abi site x
    (cCountedCoreWith host abi site (enter x.prepare) true
      (fun complete _ => cCloopBody host abi site complete))

def cloopSelected (abi : Abi) (site : Nat) (x : SelectedInputs) : CompleteResult :=
  envelope abi site x
    (countedCoreWith abi site (enter x.prepare) true (fun complete _ => cloopBody abi site complete))

theorem cloopSelectedPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (x : SelectedInputs) : cCloopSelected host abi site x = cloopSelected abi site x := by
  unfold cCloopSelected cloopSelected
  rw [envelopePublication, countedCoreWithPublication]
  · intro complete _
    exact cloopGeneratorPublication host abi site complete
  · intro complete _
    rfl

end IA64Branch.ChainEmission
