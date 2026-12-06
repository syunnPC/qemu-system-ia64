/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.ScalarPublication

open IA64HelperEmitters (Host Metadata Operand Wrapper)
open IA64GenericTail (Abi Operation Ref)

-- Address reference 0 is the selected access’s single saved address temporary.
-- Helper sites distinguish scratch operands such as ABI-extension temporaries.
inductive Assist where
  | alatBegin
  | alatEnd (addr : Ref) (size : BitVec 32)
  | mercedTouch (addr : Ref) (size : BitVec 32)

def wrapper (host : Host) : Assist → Wrapper
  | .alatBegin => IA64HelperEmitters.compiled_alat_write_begin host
  | .alatEnd .. => IA64HelperEmitters.compiled_alat_write_end host
  | .mercedTouch .. => IA64HelperEmitters.compiled_merced_dtlb1_touch host

def refs : Assist → List Ref
  | .alatBegin => [.env]
  | .alatEnd addr size | .mercedTouch addr size => [.env, addr, .i32 size]

def cAssist (host : Host) (abi : Abi) (site : Nat) (assist : Assist) : List Operation :=
  let wrap := wrapper host assist
  let input := fun x : Operand =>
    IA64GenericTail.Operand.mk x.conversion ((refs assist)[x.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrap.result.map input).toList (wrap.inputs.map input) wrap.metadata

def alatBeginInfo : Metadata :=
  ⟨"helper_info_alat_write_begin", "helper_alat_write_begin",
    "void (CPUArchState *)", "alat_write_begin", 48, 1⟩

def alatEndInfo : Metadata :=
  ⟨"helper_info_alat_write_end", "helper_alat_write_end",
    "void (CPUArchState *, uint64_t, uint32_t)", "alat_write_end", 1328, 2⟩

def mercedInfo : Metadata :=
  ⟨"helper_info_merced_dtlb1_touch", "helper_merced_dtlb1_touch",
    "void (CPUArchState *, uint64_t, uint32_t)", "merced_dtlb1_touch", 1328, 2⟩

def expectedAssist (abi : Abi) (site : Nat) : Assist → List Operation
  | .alatBegin => IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩] alatBeginInfo
  | .alatEnd addr size =>
    IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, addr⟩, ⟨.i32, .i32 size⟩] alatEndInfo
  | .mercedTouch addr size =>
    IA64GenericTail.appendCall abi site [] [⟨.ptr, .env⟩, ⟨.i64, addr⟩, ⟨.i32, .i32 size⟩] mercedInfo

theorem assistTyped (host : Host) (abi : Abi) (site : Nat) (a : Assist) :
    cAssist host abi site a = expectedAssist abi site a := by
  cases host <;> cases a <;> simp only [cAssist, IA64GenericTail.callPublication] <;> rfl

inductive AccessOp where
  | scalar (op : Op)
  | helper (op : Operation)
  deriving DecidableEq

def cAlatWrappedStore (host : Host) (abi : Abi) (site : Nat) (fullAlat : Bool) (w : Width)
    (o : Options) : List AccessOp :=
  (if fullAlat then (cAssist host abi site .alatBegin).map .helper else []) ++
    (qemuSt w o).map .scalar ++
    (if fullAlat then (cAssist host abi (site + 1) (.alatEnd (.memoryAddress 0) (BitVec.ofNat 32 w.bytes))).map
      .helper else [])

def alatWrappedStore (abi : Abi) (site : Nat) (fullAlat : Bool) (w : Width) (o : Options) : List AccessOp :=
  let memory := (scalarPlan false w o).map AccessOp.scalar
  if fullAlat then
    (expectedAssist abi site .alatBegin).map .helper ++ memory ++
      (expectedAssist abi (site + 1) (.alatEnd (.memoryAddress 0) (BitVec.ofNat 32 w.bytes))).map .helper
  else memory

theorem alatStorePublication (host : Host) (abi : Abi) (site : Nat) (fullAlat : Bool)
    (w : Width) (o : Options) :
    cAlatWrappedStore host abi site fullAlat w o = alatWrappedStore abi site fullAlat w o := by
  cases fullAlat <;> simp [cAlatWrappedStore, alatWrappedStore, assistTyped, (genericPublication w o).2]


open IA64HelperEmitters (Host)
open IA64GenericTail (Abi Operation Ref)

inductive Local where
  | address | env | field | index | rid | hit | entry
  deriving DecidableEq

inductive TlbField where
  | clock | last | valid | pageShift | base | pageMask | rid | rr
  deriving DecidableEq

inductive Lane where
  | slow | done
  deriving DecidableEq

inductive Test where
  | eq | ne | gtu | geu
  deriving DecidableEq

inductive Arg where
  | temp (t : Local)
  | literal (v : Word)
  deriving DecidableEq

inductive Bin where
  | add | mul | shl | shr | band | bxor
  deriving DecidableEq

inductive ProbeOp where
  | movI64 (dst : Local) (src : Arg)
  | binaryI64 (op : Bin) (dst : Local) (lhs rhs : Arg)
  | ldI64 (dst base : Local) (field : TlbField)
  | ld8uI64 (dst base : Local) (field : TlbField)
  | ld32uI64 (dst base : Local) (field : TlbField)
  | extractI64 (dst src : Local) (off width : Nat)
  | brcondI64 (cond : Test) (lhs rhs : Arg) (label : Lane)
  | setLabel (label : Lane)
  | helper (call : Operation)
  deriving DecidableEq

structure ProbeCaps where
  extract12 : Bool
  extractRidAt8 : Bool
  extract32 : Bool
  andRidImmediate : Bool
  extract24 : Bool
  entryBytes : Nat

def tlbMask (dst src : Local) (count : Nat) (supported : Bool) : ProbeOp :=
  if supported then .extractI64 dst src 0 count else
    .binaryI64 .band dst (.temp src) (.literal (BitVec.ofNat 64 (2 ^ count - 1)))

def regionId (c : ProbeCaps) : List ProbeOp :=
  if c.extractRidAt8 then [.extractI64 .field .field 8 24]
  else if c.extract32 then [.extractI64 .field .field 0 32,
                           .binaryI64 .shr .field (.temp .field) (.literal 8)]
  else if c.andRidImmediate then [.binaryI64 .shr .field (.temp .field) (.literal 8),
                                  tlbMask .field .field 24 c.extract24]
  else [.binaryI64 .shl .field (.temp .field) (.literal 32),
        .binaryI64 .shr .field (.temp .field) (.literal 40)]

def indexScale (n : Nat) : List ProbeOp :=
  if n = 0 then [.movI64 .index (.literal 0)]
  else if n = 2 ^ n.log2 then
    if n.log2 = 0 then [] else [.binaryI64 .shl .index (.temp .index) (.literal (BitVec.ofNat 64 n.log2))]
  else [.binaryI64 .mul .index (.temp .index) (.literal (BitVec.ofNat 64 n))]

def addressEntry : List ProbeOp :=
  [.movI64 .entry (.temp .index), .binaryI64 .add .entry (.temp .entry) (.temp .env)]

def probePreludeBytes (bytes : Nat) (c : ProbeCaps) : List ProbeOp :=
  (if bytes > 1 then
    [tlbMask .field .address 12 c.extract12,
     .brcondI64 .gtu (.temp .field) (.literal (BitVec.ofNat 64 (4096 - bytes))) .slow]
   else []) ++
  [.ldI64 .field .env .clock, .brcondI64 .eq (.temp .field) (.literal (-1)) .slow,
   .ld8uI64 .index .env .last, .binaryI64 .add .index (.temp .index) (.literal (-1)),
   .brcondI64 .geu (.temp .index) (.literal 32) .slow] ++ indexScale c.entryBytes ++ addressEntry ++
  [.ld8uI64 .field .entry .valid, .brcondI64 .eq (.temp .field) (.literal 0) .slow,
   .ldI64 .field .entry .pageShift, .brcondI64 .eq (.temp .field) (.literal 0) .slow,
   .ldI64 .field .entry .base, .binaryI64 .bxor .hit (.temp .field) (.temp .address),
   .ldI64 .field .entry .pageMask, .binaryI64 .band .hit (.temp .hit) (.temp .field),
   .brcondI64 .ne (.temp .hit) (.literal 0) .slow, .ld32uI64 .rid .entry .rid,
   .binaryI64 .shr .index (.temp .address) (.literal 61),
   .binaryI64 .shl .index (.temp .index) (.literal 3)] ++ addressEntry ++
  [.ldI64 .field .entry .rr] ++ regionId c ++
  [.brcondI64 .eq (.temp .field) (.temp .rid) .done, .setLabel .slow]

def probePrelude (w : Width) (c : ProbeCaps) : List ProbeOp := probePreludeBytes w.bytes c

def cProbe (host : Host) (abi : Abi) (site : Nat) (virtual merced : Bool) (w : Width)
    (c : ProbeCaps) : List ProbeOp :=
  if virtual && merced then
    probePrelude w c ++
      (cAssist host abi site (.mercedTouch (.memoryAddress 0) (BitVec.ofNat 32 w.bytes))).map .helper ++
      [.setLabel .done]
  else []

def expectedProbe (abi : Abi) (site : Nat) (virtual merced : Bool) (w : Width)
    (c : ProbeCaps) : List ProbeOp :=
  match virtual, merced with
  | true, true => probePrelude w c ++
      (expectedAssist abi site (.mercedTouch (.memoryAddress 0) (BitVec.ofNat 32 w.bytes))).map .helper ++
      [.setLabel .done]
  | _, _ => []

theorem probePublication (host : Host) (abi : Abi) (site : Nat) (virtual merced : Bool)
    (w : Width) (c : ProbeCaps) :
    cProbe host abi site virtual merced w c = expectedProbe abi site virtual merced w c := by
  cases virtual <;> cases merced <;> simp [cProbe, expectedProbe, assistTyped]


open IA64HelperEmitters (Host)
open IA64GenericTail (Abi)

structure NativeOptions where
  virtualAddress : Bool
  merced : Bool
  fullAlat : Bool
  caps : ProbeCaps

inductive NativeOp where
  | probe (op : ProbeOp)
  | access (op : AccessOp)
  deriving DecidableEq

def cNativeMemory (host : Host) (abi : Abi) (site : Nat) (p : Encoded.Plan)
    (n : NativeOptions) (o : Options) : List NativeOp :=
  let probe := fun w => (cProbe host abi site n.virtualAddress n.merced w n.caps).map NativeOp.probe
  let data := fun ops : List Op => ops.map (fun op => NativeOp.access (.scalar op))
  match p.scalar with
  | .load l => if l.target = 0 then [] else
      probe l.width ++ data (qemuLd l.width o) ++ data (explicitMB p.explicitAfter)
  | .store s => data (explicitMB p.explicitBefore) ++ probe s.width ++
      (cAlatWrappedStore host abi (site + 1) n.fullAlat s.width o).map .access

def nativeMemory (abi : Abi) (site : Nat) (p : Encoded.Plan)
    (n : NativeOptions) (o : Options) : List NativeOp :=
  let probe := fun w => (expectedProbe abi site n.virtualAddress n.merced w n.caps).map NativeOp.probe
  let data := fun ops : List Op => ops.map (fun op => NativeOp.access (.scalar op))
  match p.scalar with
  | .load l => if l.target = 0 then [] else
      probe l.width ++ data (scalarPlan true l.width o) ++ (if l.acquire then data [.mb 0 0x15] else [])
  | .store s => (if s.release then data [.mb 0 0x2c] else []) ++ probe s.width ++
      (alatWrappedStore abi (site + 1) n.fullAlat s.width o).map .access

theorem nativeMemoryMatches (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (tag : Encoded.Tag) (n : NativeOptions) (o : Options) :
    cNativeMemory host abi site (Encoded.architecturalPlan s tag) n o =
      nativeMemory abi site (Encoded.architecturalPlan s tag) n o := by
  have ld (w : Width) := (genericPublication w o).1
  cases tag <;>
    simp [cNativeMemory, nativeMemory, Encoded.architecturalPlan, Encoded.isStore,
      Encoded.isRelease, ld, probePublication, alatStorePublication, explicitMB]
  all_goals repeat first | split <;> simp_all | rfl

def emittedNativeMemory (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (n : NativeOptions) (o : Options) : Option (List NativeOp) :=
  let controls := {o with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}
  (Encoded.sourcePlan s).map (fun p => cNativeMemory host abi site p n controls)

def referenceNativeMemory (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (n : NativeOptions) (o : Options) : Option (List NativeOp) :=
  let controls := {o with guestBig := s.cell.guestBig, hostBig := s.cell.hostBig}
  (Encoded.guestPlan s).map (fun p => nativeMemory abi site p n controls)

-- This follows the memory-access path emitted by the admitted ordinary
-- M1–M5 generator. It projects out surrounding predicate and fault checks
-- and GR/NaT writeback. Merced and ALAT publication remain in the trace.
theorem nativeMemoryFromEncoding (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
    (n : NativeOptions) (o : Options) (_abi64 : abi.pointer64 = true)
    (_entrySize : 0 < n.caps.entryBytes ∧ n.caps.entryBytes < 2 ^ 64) :
    emittedNativeMemory host abi site s n o = referenceNativeMemory abi site s n o := by
  unfold emittedNativeMemory referenceNativeMemory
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
        exact congrArg some (nativeMemoryMatches host abi site s tag n _)
      · contradiction

theorem selectedAccess :
    (∀ (host : Host) (abi : Abi) (site : Nat) (s : Encoded.SlotInput)
        (n : NativeOptions) (o : Options), abi.pointer64 = true →
        0 < n.caps.entryBytes ∧ n.caps.entryBytes < 2 ^ 64 →
        emittedNativeMemory host abi site s n o = referenceNativeMemory abi site s n o) ∧
    (∀ (w : Width) (caps : SwapCaps) (x : Word),
       swapValue w true caps (low w x) = reverseBytes w x ∧
       low w (swapValue w false caps x) = reverseBytes w x) :=
  ⟨nativeMemoryFromEncoding, fun w caps x => ⟨unsignedLoadSwap w caps x, narrowStoreSwap w caps x⟩⟩

end TcgMemory.ScalarPublication
