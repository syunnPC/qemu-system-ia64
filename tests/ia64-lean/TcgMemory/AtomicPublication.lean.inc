/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.AtomicPublication

open ScalarPublication
open IA64HelperEmitters (Host Metadata)
open IA64GenericTail (Abi Ref Operand Operation)

inductive Kind where
  | xchg | cmpxchg | fetchAdd
  deriving DecidableEq

def helperStem : Kind → String
  | .xchg => "xchg"
  | .cmpxchg => "cmpxchg"
  | .fetchAdd => "fetch_add"

def suffix : Width → Bool → String
  | .w1, _ => "b"
  | .w2, big => if big then "w_be" else "w_le"
  | .w4, big => if big then "l_be" else "l_le"
  | .w8, big => if big then "q_be" else "q_le"

inductive AtomReg where
  | result | value | ccv | old | update | compare32 | value32 | result32
  deriving DecidableEq

inductive AtomLabel where
  | loadOnly | failed | done
  deriving DecidableEq

inductive IR where
  | probe (op : ProbeOp)
  | access (reg : AtomReg) (op : ScalarPublication.Op)
  | helper (op : Operation)
  | extractI64 (dst src : AtomReg) (width : Nat)
  | andI64 (dst src : AtomReg) (immediate : Word)
  | movI64 (dst src : AtomReg)
  | addI64 (dst lhs rhs : AtomReg)
  | movEqI64 (dst lhs rhs yes no : AtomReg)
  | truncI32 (dst src : AtomReg)
  | extendI64 (dst src : AtomReg)
  | branchGtu (operand : AtomReg) (immediate : Word) (target : AtomLabel)
  | branchNe (a b : AtomReg) (target : AtomLabel)
  | branch (target : AtomLabel)
  | label (target : AtomLabel)
  deriving DecidableEq

def role : AtomReg → Ref
  | .result => .atomicOperand 0
  | .value => .atomicOperand 1
  | .ccv => .atomicOperand 2
  | .old => .atomicOperand 3
  | .update => .atomicOperand 4
  | .compare32 => .atomicOperand 5
  | .value32 => .atomicOperand 6
  | .result32 => .atomicOperand 7

def atomicName (k : Kind) (w : Width) (big : Bool) : String :=
  "atomic_" ++ helperStem k ++ suffix w big

def helperRecord (k : Kind) (w : Width) (big : Bool) : Metadata :=
  let name := atomicName k w big
  let wide := w = .w8
  let dataType := if wide then "uint64_t" else "uint32_t"
  let extra := if k = .cmpxchg then dataType ++ ", " else ""
  let signature := dataType ++ " (CPUArchState *, uint64_t, " ++ dataType ++ ", " ++ extra ++ "uint32_t)"
  let typeMask := if k = .cmpxchg then
      if wide then 84276 else 75058
    else if wide then 10548 else 9522
  ⟨"helper_info_" ++ name, "helper_" ++ name, signature, name, typeMask, 2⟩

def atomicArgs (k : Kind) (w : Width) (oi : BitVec 32) : List Operand × List Operand :=
  let wide := w = .w8
  let out := if wide then (⟨.i64, role .result⟩ : Operand) else ⟨.i32, role .result32⟩
  let compare := if wide then (⟨.i64, role .ccv⟩ : Operand) else ⟨.i32, role .compare32⟩
  let newValue := if wide then (⟨.i64, role .value⟩ : Operand) else ⟨.i32, role .value32⟩
  let args := [⟨.ptr, .env⟩, ⟨.i64, .memoryAddress 0⟩] ++
    (if k = .cmpxchg then [compare] else []) ++ [newValue, ⟨.i32, .i32 oi⟩]
  ([out], args)

def narrowPrefix (k : Kind) (w : Width) : List IR :=
  if w = .w8 then []
  else (if k = .cmpxchg then [.truncI32 .compare32 .ccv] else []) ++ [.truncI32 .value32 .value]

def narrowSuffix (w : Width) : List IR :=
  if w = .w8 then [] else [.extendI64 .result .result32]

def cParallel (abi : Abi) (site : Nat) (k : Kind) (w : Width) (o : Options) : List IR :=
  let oi := memopIdx (cCanonical w o) o.mmu
  let (out, args) := atomicArgs k w oi
  narrowPrefix k w ++
    (IA64GenericTail.cAppendCall abi site out args (helperRecord k w o.guestBig)).map .helper ++
    narrowSuffix w

def parallelIR (abi : Abi) (site : Nat) (k : Kind) (w : Width) (o : Options) : List IR :=
  let oi := memopIdx (descriptor w (requestedEndian w o) o.parallel) o.mmu
  let (out, args) := atomicArgs k w oi
  narrowPrefix k w ++
    (IA64GenericTail.appendCall abi site out args (helperRecord k w o.guestBig)).map .helper ++
    narrowSuffix w

structure Caps where
  extract8 : Bool
  extract16 : Bool
  extract32 : Bool

def extend (w : Width) (c : Caps) (dst src : AtomReg) : IR :=
  match w with
  | .w1 => if c.extract8 then .extractI64 dst src 8 else .andI64 dst src 255
  | .w2 => if c.extract16 then .extractI64 dst src 16 else .andI64 dst src 65535
  | .w4 => if c.extract32 then .extractI64 dst src 32 else .andI64 dst src 0xffffffff
  | .w8 => .movI64 dst src

def accesses (r : AtomReg) (ops : List ScalarPublication.Op) : List IR :=
  ops.map (IR.access r)

def cSerial (k : Kind) (w : Width) (c : Caps) (o : Options) : List IR :=
  let ld := accesses .old (qemuLd w o)
  let st := accesses .update (qemuSt w o)
  match k with
  | .cmpxchg => [extend w c .update .ccv] ++ ld ++
      [.movEqI64 .update .old .update .value .old] ++ st ++ [.movI64 .result .old]
  | .xchg => ld ++ [extend w c .update .value] ++ st ++ [extend w c .result .old]
  | .fetchAdd => ld ++ [extend w c .update .value, .addI64 .update .old .update] ++ st ++
      [extend w c .result .old]

def serialIR (k : Kind) (w : Width) (c : Caps) (o : Options) : List IR :=
  let ld := accesses .old (scalarPlan true w o)
  let st := accesses .update (scalarPlan false w o)
  match k with
  | .cmpxchg => [extend w c .update .ccv] ++ ld ++
      [.movEqI64 .update .old .update .value .old] ++ st ++ [.movI64 .result .old]
  | .xchg => ld ++ [extend w c .update .value] ++ st ++ [extend w c .result .old]
  | .fetchAdd => ld ++ [extend w c .update .value, .addI64 .update .old .update] ++ st ++
      [extend w c .result .old]

private theorem canonicalMatches (w : Width) (o : Options) :
    cCanonical w o = descriptor w (requestedEndian w o) o.parallel := by
  rcases o with ⟨guest, host, order, parallel, mmu, swapping, ops, plugin⟩
  cases w <;> cases guest <;> cases host <;> cases parallel <;> simp [cCanonical, descriptor, requestedEndian, sizeCode] <;> bv_decide

theorem parallelMatches (abi : Abi) (site : Nat) (k : Kind) (w : Width) (o : Options) :
    cParallel abi site k w o = parallelIR abi site k w o := by
  simp [cParallel, parallelIR, canonicalMatches, IA64GenericTail.callPublication]

theorem serialMatches (k : Kind) (w : Width) (c : Caps) (o : Options) :
    cSerial k w c o = serialIR k w c o := by
  obtain ⟨ld, st⟩ := genericPublication w o
  cases k <;> simp [cSerial, serialIR, ld, st]

def rmwMask (w : Width) : Word :=
  ((1 : Word) <<< (w.bytes * 8)) - 1

def cancelInfo : Metadata :=
  ⟨"helper_info_alat_write_cancel", "helper_alat_write_cancel",
    "void (CPUArchState *)", "alat_write_cancel", 48, 1⟩

def ia64CompareInfo : Metadata :=
  ⟨"helper_info_cmpxchg", "helper_cmpxchg",
    "uint64_t (CPUArchState *, uint64_t, uint64_t, uint64_t, uint32_t)", "cmpxchg", 84276, 0⟩

def compareArgs (w : Width) : List Operand :=
  [⟨.ptr, .env⟩, ⟨.i64, .memoryAddress 0⟩, ⟨.i64, role .ccv⟩, ⟨.i64, role .value⟩,
    ⟨.i32, .i32 (BitVec.ofNat 32 w.bytes)⟩]

structure Context where
  loadStore : Options
  probe : NativeOptions
  ext : Caps
  exitAfterBundle : Bool
  release : Bool
  acquire : Bool

def guardCompare (w : Width) : List IR :=
  if w.bytes < 8 then [.branchGtu .ccv (rmwMask w) .loadOnly] else []

def narrowDone (w : Width) (ops : List ScalarPublication.Op) : List IR :=
  if w.bytes < 8 then [.branch .done, .label .loadOnly] ++ accesses .result ops else []

def compareAlat (full : Bool) (finish cancel : List IR) : List IR :=
  if full then [.branchNe .result .ccv .failed] ++ finish ++ [.branch .done, .label .failed] ++ cancel
  else []

def cRmw (host : Host) (abi : Abi) (site : Nat) (k : Kind) (w : Width) (c : Context) : List IR :=
  let n := c.probe
  let o := c.loadStore
  let before := if n.fullAlat then (cAssist host abi (site + 1) .alatBegin).map IR.helper else []
  let after := (cAssist host abi (site + 3) (.alatEnd (.memoryAddress 0) (BitVec.ofNat 32 w.bytes))).map IR.helper
  let rmw := if o.parallel then cParallel abi (site + 2) k w o else cSerial k w c.ext o
  let body := if k = .cmpxchg then
    if c.exitAfterBundle then
      (IA64GenericTail.cAppendCall abi (site + 2) [⟨.i64, role .result⟩] (compareArgs w) ia64CompareInfo).map IR.helper
    else
      let cancel := (IA64GenericTail.cAppendCall abi (site + 4) [] [⟨.ptr, .env⟩] cancelInfo).map IR.helper
      guardCompare w ++ before ++ rmw ++ compareAlat n.fullAlat after cancel ++ narrowDone w (qemuLd w o) ++ [.label .done]
    else before ++ rmw ++ if n.fullAlat then after else []
  (if c.release then [.access .result (.mb 0 0x2c)] else []) ++
    (cProbe host abi site n.virtualAddress n.merced w n.caps).map IR.probe ++ body ++
    (if c.acquire then [.access .result (.mb 0 0x15)] else [])

def emittedRmw (abi : Abi) (site : Nat) (k : Kind) (w : Width) (c : Context) : List IR :=
  let n := c.probe
  let o := c.loadStore
  let before := if n.fullAlat then (expectedAssist abi (site + 1) .alatBegin).map IR.helper else []
  let after := (expectedAssist abi (site + 3) (.alatEnd (.memoryAddress 0) (BitVec.ofNat 32 w.bytes))).map IR.helper
  let rmw := if o.parallel then parallelIR abi (site + 2) k w o else serialIR k w c.ext o
  let body := match k with
    | .cmpxchg =>
      if c.exitAfterBundle then
        (IA64GenericTail.appendCall abi (site + 2) [⟨.i64, role .result⟩] (compareArgs w) ia64CompareInfo).map IR.helper
      else
        let cancel := (IA64GenericTail.appendCall abi (site + 4) [] [⟨.ptr, .env⟩] cancelInfo).map IR.helper
        guardCompare w ++ before ++ rmw ++ compareAlat n.fullAlat after cancel ++
          narrowDone w (scalarPlan true w o) ++ [.label .done]
    | _ => before ++ rmw ++ if n.fullAlat then after else []
  (if c.release then [.access .result (.mb 0 0x2c)] else []) ++
    (expectedProbe abi site n.virtualAddress n.merced w n.caps).map IR.probe ++ body ++
    (if c.acquire then [.access .result (.mb 0 0x15)] else [])

-- Equality of publication streams. The load-only leg retains the generic
-- load emitted by the translator, including its actual default-order mask.
theorem selectedRmw (host : Host) (abi : Abi) (site : Nat) (k : Kind) (w : Width) (c : Context)
    (_abi64 : abi.pointer64 = true) (_entry : 0 < c.probe.caps.entryBytes ∧ c.probe.caps.entryBytes < 2 ^ 64) :
    cRmw host abi site k w c = emittedRmw abi site k w c := by
  cases k <;> simp [cRmw, emittedRmw, probePublication, assistTyped, parallelMatches, serialMatches,
    IA64GenericTail.callPublication, (genericPublication w c.loadStore).1]


end TcgMemory.AtomicPublication
