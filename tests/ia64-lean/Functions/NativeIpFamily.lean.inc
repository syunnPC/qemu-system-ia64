/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace NativeIpFamily

open FullDecodeSpec FullDecodeImplementation
open NativeRegisterEmission (Flags GenericIR)
open NativeTransferEmission (Kind Options cBody expectedBody checkFrame helper wordOf)
open IA64GenericBookkeeping (moveIR andIR)

set_option maxHeartbeats 3000000

structure View where
  gr : IA64Tcg.Reg → Word
  nat : Nat → Word

def view (s : IA64Tcg.State α) : View := ⟨s.gr, s.natWord⟩

/-- Interpret only the GR and NaT registers modified by the selected
    successful MOV-IP path. Dirty hints do not write these two files. -/
def executeOp (v : View) : GenericIR → Option View
  | .movI64 (.gr dst) (.literal value) =>
      some {v with gr := IA64Tcg.update v.gr dst value}
  | .movI64 (.dirty _) _ => some v
  | .movI64 (.nat dst) (.literal value) =>
      some {v with nat := IA64Tcg.update v.nat dst.val value}
  | .movI64 (.nat dst) (.nat src) =>
      some {v with nat := IA64Tcg.update v.nat dst.val (v.nat src.val)}
  | .orI64 (.dirty dst) (.dirty src) (.literal _) =>
      if dst = src then some v else none
  | .andI64 (.nat dst) (.nat src) (.literal mask) =>
      some {v with nat := IA64Tcg.update v.nat dst.val (v.nat src.val &&& mask)}
  | .extractI64 (.nat dst) (.nat src) 0 63 =>
      let bits := ((v.nat src.val).extractLsb' 0 63).zeroExtend 64
      some {v with nat := IA64Tcg.update v.nat dst.val bits}
  | _ => none

def execute (v : View) (ops : List GenericIR) : Option View := ops.foldlM executeOp v

theorem executeCons (v : View) (op : GenericIR) (ops : List GenericIR) :
    execute v (op :: ops) = (executeOp v op).bind (fun state => execute state ops) := rfl


def writeCode (f : Options) (i : IA64Tcg.Slot) : List GenericIR :=
  NativeTransferEmission.writeReadResult f i (.literal i.ip) (NativeTransferEmission.knownNat f i.dst)
    (NativeTransferEmission.specDirty f i.dst) (NativeTransferEmission.specNatClear f i.dst)

theorem bodyProjection (host : IA64HelperEmitters.Host) (f : Options)
    (site : Nat) (x : NativeTransferEmission.Instruction) :
    cBody .fromIp x f host site = checkFrame (helper f) f site x.slot ++ writeCode f x.slot := by
  rw [NativeTransferEmission.body_matches]
  rfl

theorem wordOfValue (r : IA64Tcg.Reg) : (wordOf r).val = IA64Tcg.wordIndex r := by
  have bound : r.val < 128 := r.isLt
  simp [wordOf, IA64Tcg.wordIndex, Fin.ofNat', Nat.mod_eq_of_lt (show r.val / 64 < 2 by omega)]

theorem bitBound (r : IA64Tcg.Reg) : IA64Tcg.bitIndex r < 64 := by
  have bound : r.val % 64 < 64 := Nat.mod_lt _ (by decide)
  simpa [IA64Tcg.bitIndex, BitVec.lt_def, BitVec.toNat_ofNat,
    Nat.mod_eq_of_lt (show r.val % 64 < 2^64 by omega)] using bound

theorem executeMask (v : View) (index : Fin 2) (mask : Word) :
    execute v (andIR (.nat index) (.nat index) mask) =
      some {v with nat := IA64Tcg.update v.nat index.val (v.nat index.val &&& mask)} := by
  unfold andIR
  split
  · rename_i zero
    subst mask
    simp [moveIR, execute, executeOp]
  · split
    · rename_i ones
      subst mask
      have unchanged (x : BitVec 64) : x &&& 18446744073709551615#64 = x := by bv_decide
      simp [moveIR, execute, unchanged, IA64Tcg.updateSelf]
    · rfl

theorem executeClear (f : Options) (v : View) (r : IA64Tcg.Reg) :
    let bits := IA64Integer.SDM.replaceNaT (v.nat (IA64Tcg.wordIndex r)) (IA64Tcg.bitIndex r) false
    execute v (NativeTransferEmission.specNatClear f r) =
      some {v with nat := IA64Tcg.update v.nat (IA64Tcg.wordIndex r) bits} := by
  dsimp only
  have amt : (1#64 <<< (r.val % 64)) = 1#64 <<< IA64Tcg.bitIndex r := by
    rw [BitVec.shiftLeft_eq']
    simp [IA64Tcg.bitIndex, Nat.mod_eq_of_lt (show r.val % 64 < 2^64 by
      have := Nat.mod_lt r.val (by decide : 0 < 64)
      omega)]
  by_cases endpoint : r.val % 64 = 63 ∧ f.extract 0 63 = true
  · have high : IA64Tcg.bitIndex r = 63 := by simp [IA64Tcg.bitIndex, endpoint.1]
    have cut (v : Word) : (v.extractLsb' 0 63).zeroExtend 64 = v &&& ~~~(1#64 <<< 63#64) := by
      bv_decide
    simp [NativeTransferEmission.specNatClear, endpoint, execute, executeOp, wordOfValue, high,
      IA64Integer.SDM.replaceNaT, cut]
  · simp only [NativeTransferEmission.specNatClear, if_neg endpoint, executeMask,
      wordOfValue, IA64Integer.SDM.replaceNaT, Bool.false_eq_true, if_false, amt]

theorem dirtyPrefix (f : Options) (v : View) (r : IA64Tcg.Reg) (ops : List GenericIR) :
    execute v (NativeTransferEmission.specDirty f r ++ ops) = execute v ops := by
  dsimp only [NativeTransferEmission.specDirty]
  split
  · rfl
  · unfold IA64GenericBookkeeping.orIR
    split
    · simp [moveIR, executeCons, executeOp]
    · split <;> simp [moveIR, executeCons, executeOp]

theorem executeWrite (s : IA64Tcg.State α) (i : IA64Tcg.Slot) (f : Options)
    (valid : IA64Tcg.SDM.legalTarget s i.dst = true)
    (sound : NativeTransferEmission.knownNat f i.dst = some false → IA64Tcg.SDM.nat s i.dst = false) :
    execute (view s) (writeCode f i) = some (view (IA64Tcg.SDM.commit s i.dst i.ip false)) := by
  have nr : i.dst ≠ 0 := by intro z; simp [IA64Tcg.SDM.legalTarget, z] at valid
  simp only [writeCode, NativeTransferEmission.writeReadResult, if_neg nr]
  have move : moveIR (Label := NativeRegisterEmission.Label) (.gr i.dst) (.literal i.ip) = [.movI64 (.gr i.dst) (.literal i.ip)] := rfl
  rw [move]
  simp only [List.cons_append, List.nil_append, executeCons, executeOp, Option.some_bind, dirtyPrefix]
  by_cases clear : NativeTransferEmission.knownNat f i.dst = some false
  · rw [if_pos clear]
    have bit : (((s.natWord (IA64Tcg.wordIndex i.dst) >>> IA64Tcg.bitIndex i.dst) &&& 1#64) != 0) = false := by
      simpa [IA64Tcg.SDM.nat, nr] using sound clear
    have same := IA64Tcg.replacePackedBit (s.natWord (IA64Tcg.wordIndex i.dst))
      (IA64Tcg.bitIndex i.dst) (bitBound i.dst)
    rw [bit] at same
    simp [execute, view, IA64Tcg.SDM.commit, same, IA64Tcg.updateSelf]
  · rw [if_neg clear, executeClear]
    rfl

inductive Result where
  | nullified (v : View)
  | illegal (ip raw : Word) (slot : Fin 3) (v : View)
  | committed (v : View)

def cPredicate (flags : Flags) (s : IA64Tcg.State α) (i : IA64Tcg.Slot) : Bool :=
  match NativeRegisterEmission.cFact flags.zero flags.one i.qp with
  | some value => value
  | none => i.qp == 0 || s.pr i.qp

def cFrameAllows (f : Options) (s : IA64Tcg.State α) (i : IA64Tcg.Slot) : Bool :=
  if i.dst = 0 then false
  else if 32 ≤ i.dst.val ∧ f.checkedSof.toNat < i.dst.val - 32 + 1
  then decide (i.dst.val - 32 < s.sof)
  else true

theorem framePublication (f : Options) (s : IA64Tcg.State α) (i : IA64Tcg.Slot)
    (bound : f.checkedSof.toNat ≤ s.sof) :
    cFrameAllows f s i = IA64Tcg.SDM.legalTarget s i.dst := by
  by_cases zero : i.dst = 0
  · simp [cFrameAllows, IA64Tcg.SDM.legalTarget, zero]
  by_cases low : i.dst.val < 32
  · simp [cFrameAllows, IA64Tcg.SDM.legalTarget, zero, low, Nat.not_le.mpr low]
  · have high := Nat.le_of_not_gt low
    by_cases cached : f.checkedSof.toNat < i.dst.val - 32 + 1
    · have cmp : i.dst.val - 32 < s.sof ↔ i.dst.val < 32 + s.sof := by omega
      simp [cFrameAllows, IA64Tcg.SDM.legalTarget, zero, low, high, cached, cmp]
    · have fits : i.dst.val < 32 + s.sof := by omega
      simp [cFrameAllows, IA64Tcg.SDM.legalTarget, zero, low, high, cached, fits]

def executeSelected (flags : Flags) (f : Options) (s : IA64Tcg.State α) (i : IA64Tcg.Slot) : Option Result :=
  if !cPredicate flags s i then some (.nullified (view s))
  else if !cFrameAllows f s i then some (.illegal i.ip i.raw i.ri (view s))
  else (execute (view s) (writeCode f i)).map .committed

def reference (s : IA64Tcg.State α) (i : IA64Tcg.Slot) : Result :=
  if !IA64Tcg.SDM.qualified s i.qp then .nullified (view s)
  else if !IA64Tcg.SDM.legalTarget s i.dst then .illegal i.ip i.raw i.ri (view s)
  else .committed (view (IA64Tcg.SDM.commit s i.dst i.ip false))

theorem selectedStep (flags : Flags) (f : Options) (s : IA64Tcg.State α) (i : IA64Tcg.Slot)
    (predicate : ∀ b, NativeRegisterEmission.specFact flags.zero flags.one i.qp = some b →
      IA64Tcg.SDM.qualified s i.qp = b)
    (frame : f.checkedSof.toNat ≤ s.sof)
    (nat : NativeTransferEmission.knownNat f i.dst = some false → IA64Tcg.SDM.nat s i.dst = false) :
    executeSelected flags f s i = some (reference s i) := by
  have qp : cPredicate flags s i = IA64Tcg.SDM.qualified s i.qp := by
    unfold cPredicate
    rw [NativeRegisterEmission.cachedQualifier_matches]
    cases fact : NativeRegisterEmission.specFact flags.zero flags.one i.qp
    · rfl
    · exact (predicate _ fact).symm
  unfold executeSelected reference
  rw [qp, framePublication f s i frame]
  cases qualified : IA64Tcg.SDM.qualified s i.qp
  · simp [qualified]
  · cases valid : IA64Tcg.SDM.legalTarget s i.dst
    · simp [qualified, valid]
    · simp [qualified, valid, executeWrite s i f valid nat]

def Family : Prop :=
  Kind.encoding .fromIp 0x10000000000000#64 0x6000#64 1 ∧
  NativeTransferEmission.Contract .fromIp ∧
  ∀ (low high ip : Word) (index : BitVec 2) (host : IA64HelperEmitters.Host)
    (s : IA64Tcg.State Unit) (flags : Flags) (f : Options) (site : Nat),
    Kind.encoding .fromIp low high index →
    let x := Kind.record .fromIp (slotBits low high index) ip index
    (∀ b, NativeRegisterEmission.specFact flags.zero flags.one x.slot.qp = some b →
      IA64Tcg.SDM.qualified s x.slot.qp = b) →
    f.checkedSof.toNat ≤ s.sof →
    (NativeTransferEmission.knownNat f x.slot.dst = some false → IA64Tcg.SDM.nat s x.slot.dst = false) →
    let actual := Kind.project .fromIp (bundleMOV_CURRENT_IP low high ip index)
    cBody .fromIp actual f host site = checkFrame (helper f) f site x.slot ++ writeCode f x.slot ∧
    executeSelected flags f s x.slot = some (reference s x.slot)

theorem family : Family := by
  refine ⟨?_, NativeTransferEmission.fromIpPublication, ?_⟩
  · unfold Kind.encoding aBundleEncoding formUnit aEncoding
    decide
  · intro low high ip index host s flags f site admitted x p frame n actual
    have record : actual = x := NativeTransferEmission.record_matches .fromIp low high ip index admitted
    rw [record]
    exact ⟨bodyProjection host f site x, selectedStep flags f s x.slot p frame n⟩

end NativeIpFamily
