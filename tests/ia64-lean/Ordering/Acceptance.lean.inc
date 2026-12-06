/- SPDX-License-Identifier: GPL-2.0-or-later -/
import Std.Tactic.BVDecide

namespace IA64Acceptance

inductive Command where
  | load | store (value : BitVec 64) | fence

inductive Event where
  | issueLoad
  | returnedLoad (value : BitVec 64)
  | issueStore
  | acceptedStore (value : BitVec 32)
  | acceptanceFence
  deriving DecidableEq

-- The aligned, successful 4-byte TCG slow path invokes the IOSAPIC
-- callback synchronously. The write point is the selector assignment.
-- The read completion point is the value returned by the TCG MMIO helper.
def step (selector : BitVec 32) : Command → BitVec 32 × List Event
  | .load => (selector, [.issueLoad, .returnedLoad (selector.zeroExtend 64)])
  | .store value =>
    let next := value.extractLsb' 0 32
    (next, [.issueStore, .acceptedStore next])
  | .fence => (selector, [.acceptanceFence])

def run (selector : BitVec 32) : List Command → BitVec 32 × List Event
  | [] => (selector, [])
  | command :: remaining =>
    let (next, trace) := step selector command
    let (final, tail) := run next remaining
    (final, trace ++ tail)

-- The acceptance rule covers every initiated transaction separately.
-- A store must be accepted and a read must return data.
inductive Complete : List Event → Prop
  | nil : Complete []
  | read value tail : Complete tail →
    Complete (.issueLoad :: .returnedLoad value :: tail)
  | write value tail : Complete tail →
    Complete (.issueStore :: .acceptedStore value :: tail)
  | fence tail : Complete tail → Complete (.acceptanceFence :: tail)

theorem completePrefix (selector : BitVec 32) (program : List Command) :
    Complete (run selector program).2 := by
  induction program generalizing selector with
  | nil => exact .nil
  | cons command tail ih =>
    cases command with
    | load => exact .read _ _ (ih selector)
    | store value => exact .write _ _ (ih (value.extractLsb' 0 32))
    | fence => exact .fence _ (ih selector)

theorem runAppend (selector : BitVec 32) (prefixCommands suffixCommands : List Command) :
    run selector (prefixCommands ++ suffixCommands) =
      let (middle, left) := run selector prefixCommands
      let (last, right) := run middle suffixCommands
      (last, left ++ right) := by
  induction prefixCommands generalizing selector with
  | nil => simp [run]
  | cons command tail ih =>
    simp [run, ih, List.append_assoc]

-- SDM v2 §11.1. Each preceding selector transaction is completed in
-- the part before the fence, before the issuing CPU starts its suffix.
theorem completesBeforeSuffix (selector : BitVec 32)
    (before after : List Command) :
    ∃ prior next, (run selector (before ++ .fence :: after)).2 =
      prior ++ .acceptanceFence :: next ∧
      Complete prior := by
  refine ⟨(run selector before).2, (run (run selector before).1 after).2,
    ?_, completePrefix selector before⟩
  rw [runAppend]
  rfl

theorem selectorValue (selector : BitVec 32) (value : BitVec 64) :
    run selector [.store value, .fence, .load] =
      (BitVec.ofNat 32 value.toNat,
       [.issueStore, .acceptedStore (BitVec.ofNat 32 value.toNat),
        .acceptanceFence, .issueLoad,
        .returnedLoad (value &&& 0xffffffff#64)]) := by
  simp [run, step]
  all_goals bv_decide

def helperLoad (value : BitVec 64) : List Event :=
  if Source.readAccessor = [.callback, .result, .success] then
    [.issueLoad, .returnedLoad value] else [.issueLoad]

def helperStore (value : BitVec 32) : List Event :=
  if Source.writeAccessor = [.callback, .success] then
    [.issueStore, .acceptedStore value] else [.issueStore]

theorem helperLoadEvents (value : BitVec 64) :
    helperLoad value = [.issueLoad, .returnedLoad value] := by
  rfl

theorem helperStoreEvents (value : BitVec 32) :
    helperStore value = [.issueStore, .acceptedStore value] := by
  rfl

def sourceVpcStep (selector : BitVec 32) :
    Command → BitVec 32 × List Event
  | .load =>
    let result : BitVec Source.selectorOutputBits := selector.setWidth _
    (selector, helperLoad (result.setWidth 64))
  | .store value =>
    let cast : BitVec Source.selectorInputBits := value.setWidth _
    let next : BitVec 32 := cast.setWidth 32
    (next, helperStore next)
  | .fence => (selector, [.acceptanceFence])

theorem sourceVpcStepMatches (selector : BitVec 32) (command : Command) :
    sourceVpcStep selector command = step selector command := by
  cases command <;> simp [sourceVpcStep, step, helperLoadEvents, helperStoreEvents,
    Source.selectorInputBits, Source.selectorOutputBits]
  bv_decide

def sourceVpcRun (selector : BitVec 32) : List Command → BitVec 32 × List Event
  | [] => (selector, [])
  | command :: remaining =>
    let (next, events) := sourceVpcStep selector command
    let (final, tail) := sourceVpcRun next remaining
    (final, events ++ tail)

theorem sourceVpcRunMatches (selector : BitVec 32) (program : List Command) :
    sourceVpcRun selector program = run selector program := by
  induction program generalizing selector with
  | nil => rfl
  | cons command tail ih =>
    simp [sourceVpcRun, run, sourceVpcStepMatches, ih]

-- The endpoint has already been selected by lookup for aligned,
-- little-endian, successful four-byte accesses. The projection follows one
-- issuing vCPU with no intervening selector reset or other writer.
def vpcSelector (psrDt success eventfd : Bool) (address : BitVec 64)
    (selector : BitVec 32) (program : List Command) :
    Option (BitVec 32 × List Event) :=
  if psrDt = false ∧ success = true ∧ eventfd = false ∧
     address = 0x8000000080110000#64 then
    some (sourceVpcRun selector program)
  else none

theorem scopedVpcSelector :
    (∀ selector before after,
      ∃ final prior next,
        vpcSelector false true false 0x8000000080110000#64 selector
          (before ++ .fence :: after) =
          some (final, prior ++ .acceptanceFence :: next) ∧ Complete prior) ∧
    (∀ selector value,
      vpcSelector false true false 0x8000000080110000#64 selector
        [.store value, .fence, .load] =
        some (BitVec.ofNat 32 value.toNat,
          [.issueStore, .acceptedStore (BitVec.ofNat 32 value.toNat),
           .acceptanceFence, .issueLoad, .returnedLoad (value &&& 0xffffffff#64)])) := by
  constructor
  · intro selector before after
    obtain ⟨prior, next, trace, allCompleted⟩ := completesBeforeSuffix selector before after
    refine ⟨(run selector (before ++ .fence :: after)).1, prior, next, ?_, allCompleted⟩
    simp [vpcSelector, sourceVpcRunMatches, ← trace]
  · intro selector value
    simp [vpcSelector, sourceVpcRunMatches, selectorValue]

structure NvramWord where
  byte0 : BitVec 8
  byte1 : BitVec 8
  byte2 : BitVec 8
  byte3 : BitVec 8

def nvramStore4 (value : BitVec 64) : NvramWord :=
  let stride := Source.nvramStoreStride
  let byteAt := fun n => (value.extractLsb' (n * stride) Source.nvramByteBits).setWidth 8
  ⟨byteAt 0, byteAt 1, byteAt 2, byteAt 3⟩

def nvramLoad4 (word : NvramWord) : BitVec 64 :=
  let stride := Source.nvramLoadStride
  word.byte0.zeroExtend 64 ||| (word.byte1.zeroExtend 64 <<< stride) |||
  (word.byte2.zeroExtend 64 <<< (2 * stride)) ||| (word.byte3.zeroExtend 64 <<< (3 * stride))

def packNvram (word : NvramWord) : BitVec 32 := (nvramLoad4 word).extractLsb' 0 32

-- A successful four-byte store at PDH offset 0x100 takes the byte-copy
-- branch. Acceptance is the completion of its fourth byte assignment.
def zxNvramStep (old : NvramWord) : Command → NvramWord × List Event
  | .load => (old, helperLoad (nvramLoad4 old))
  | .store value =>
    let next := nvramStore4 value
    (next, helperStore (packNvram next))
  | .fence => (old, [.acceptanceFence])

def zxNvramRun (word : NvramWord) : List Command → NvramWord × List Event
  | [] => (word, [])
  | command :: rest =>
    let (next, event) := zxNvramStep word command
    let (final, trace) := zxNvramRun next rest
    (final, event ++ trace)

theorem nvramStoreWord (value : BitVec 64) :
    packNvram (nvramStore4 value) = value.extractLsb' 0 32 := by
  unfold packNvram nvramStore4 nvramLoad4
  unfold Source.nvramLoadStride Source.nvramStoreStride Source.nvramByteBits
  bv_decide

theorem nvramZeroExtended (word : NvramWord) :
    (packNvram word).zeroExtend 64 = nvramLoad4 word := by
  cases word with
  | mk byte0 byte1 byte2 byte3 =>
    unfold packNvram nvramLoad4
    simp only [Source.nvramLoadStride]
    dsimp
    bv_decide

theorem nvramMirrors (word : NvramWord) (program : List Command) :
    (packNvram (zxNvramRun word program).1, (zxNvramRun word program).2) =
      run (packNvram word) program := by
  induction program generalizing word with
  | nil => rfl
  | cons command rest ih =>
    cases command with
    | load =>
      simp [zxNvramRun, zxNvramStep, run, step, helperLoadEvents, ← nvramZeroExtended, ← ih]
    | store value =>
      simp [zxNvramRun, zxNvramStep, run, step, helperStoreEvents, ← nvramStoreWord value, ← ih]
    | fence =>
      simp [zxNvramRun, zxNvramStep, run, step, ← ih]

def zxNvram (psrDt success eventfd : Bool) (address : BitVec 64)
    (word : NvramWord) (program : List Command) :
    Option (NvramWord × List Event) :=
  if psrDt = false ∧ success = true ∧ eventfd = false ∧
     address = 0x80000000feb00100#64 then
    some (zxNvramRun word program)
  else none

theorem scopedZxNvram :
    (∀ word before after,
      ∃ final prior next,
        zxNvram false true false 0x80000000feb00100#64 word
          (before ++ .fence :: after) =
          some (final, prior ++ .acceptanceFence :: next) ∧ Complete prior) ∧
    (∀ word value,
      ∃ final,
        zxNvram false true false 0x80000000feb00100#64 word [.store value, .fence, .load] =
        some (final, [.issueStore, .acceptedStore (BitVec.ofNat 32 value.toNat),
          .acceptanceFence, .issueLoad, .returnedLoad (value &&& 0xffffffff#64)]) ∧
        packNvram final = BitVec.ofNat 32 value.toNat) := by
  constructor
  · intro word before after
    obtain ⟨prior, next, trace, completed⟩ :=
      completesBeforeSuffix (packNvram word) before after
    have mirrors := congrArg Prod.snd (nvramMirrors word (before ++ .fence :: after))
    refine ⟨(zxNvramRun word (before ++ .fence :: after)).1, prior, next, ?_, completed⟩
    have eqTrace : (zxNvramRun word (before ++ .fence :: after)).2 =
        prior ++ .acceptanceFence :: next := mirrors.trans trace
    simp [zxNvram, ← eqTrace]
  · intro word value
    let program := [Command.store value, .fence, .load]
    let result := zxNvramRun word program
    have outcome := (nvramMirrors word program).trans (selectorValue (packNvram word) value)
    refine ⟨result.1, ?_, congrArg Prod.fst outcome⟩
    have trace := congrArg Prod.snd outcome
    change result.2 = [.issueStore, .acceptedStore (BitVec.ofNat 32 value.toNat),
      .acceptanceFence, .issueLoad, .returnedLoad (value &&& 0xffffffff#64)] at trace
    change some result = some (result.1, _)
    rw [← trace]

end IA64Acceptance
