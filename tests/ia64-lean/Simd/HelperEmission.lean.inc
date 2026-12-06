/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64GenericTail
open IA64GenericBookkeeping (GenericIR moveIR)

inductive HelperKind where
  | averageSubtract | pack | multiply | compare | extremum
  deriving DecidableEq

def cGrSrc (reg : Fin 128) : Ref :=
  if reg.val = 0 then .i64 0 else .gr reg

def cHelper (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (kind : HelperKind)
    (selector : BitVec 32) (a b : Fin 128) (shift : Word) : List Operation :=
  let wrapper := match kind with
    | .averageSubtract => IA64HelperEmitters.compiled_simd_pavg host
    | .pack => IA64HelperEmitters.compiled_simd_pack host
    | .multiply => IA64HelperEmitters.compiled_simd_pmpy host
    | .compare => IA64HelperEmitters.compiled_simd_pcmp host
    | .extremum => IA64HelperEmitters.compiled_simd_pminmax host
  let handles := [Ref.simdResult site, .i32 selector, cGrSrc a, cGrSrc b, .i32 (shift.setWidth 32)]
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map operand).toList (wrapper.inputs.map operand) wrapper.metadata

def helper (abi : Abi) (site : Nat) (kind : HelperKind) (selector : BitVec 32)
    (a b : Fin 128) (shift : Word) : List Operation :=
  let name := match kind with
    | .averageSubtract => "simd_pavg"
    | .pack => "simd_pack"
    | .multiply => "simd_pmpy"
    | .compare => "simd_pcmp"
    | .extremum => "simd_pminmax"
  let args :=
    [⟨.i32, .i32 selector⟩, ⟨.i64, cGrSrc a⟩, ⟨.i64, cGrSrc b⟩] ++
    if kind = .multiply then [Operand.mk .i32 (.i32 (shift.setWidth 32))] else []
  let signature := if kind = .multiply then "uint64_t (uint32_t, uint64_t, uint64_t, uint32_t)"
    else "uint64_t (uint32_t, uint64_t, uint64_t)"
  let mask := if kind = .multiply then 10516 else 2324
  appendCall abi site [⟨.i64, .simdResult site⟩] args
    ⟨"helper_info_" ++ name, "helper_" ++ name, signature, name, mask, 5⟩

theorem helperEmission (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : HelperKind) (selector : BitVec 32) (a b : Fin 128) (shift : Word) :
    cHelper host abi site kind selector a b shift = helper abi site kind selector a b shift := by
  cases host <;> cases kind <;> simp only [cHelper, callPublication] <;> rfl

inductive HelperOpcode where
  | pavgsub1 | pavgsub2 | pack2sss | pack2uss | pack4sss
  | pmpy2l | pmpy2r | pmpysh2 | pmpysh2u
  deriving DecidableEq

def cSelector (opcode : HelperOpcode) : HelperKind × BitVec 32 :=
  if opcode = .pavgsub1 then (.averageSubtract, 2)
  else if opcode = .pavgsub2 then (.averageSubtract, 3)
  else if opcode = .pack2sss then (.pack, 0)
  else if opcode = .pack2uss then (.pack, 1)
  else if opcode = .pack4sss then (.pack, 2)
  else if opcode = .pmpy2l then (.multiply, 0)
  else if opcode = .pmpy2r then (.multiply, 1)
  else if opcode = .pmpysh2 then (.multiply, 2)
  else (.multiply, 3)

def selector : HelperOpcode → HelperKind × BitVec 32
  | .pavgsub1 => (.averageSubtract, 2)
  | .pavgsub2 => (.averageSubtract, 3)
  | .pack2sss => (.pack, 0)
  | .pack2uss => (.pack, 1)
  | .pack4sss => (.pack, 2)
  | .pmpy2l => (.multiply, 0)
  | .pmpy2r => (.multiply, 1)
  | .pmpysh2 => (.multiply, 2)
  | .pmpysh2u => (.multiply, 3)

theorem selectorEmission (opcode : HelperOpcode) : cSelector opcode = selector opcode := by
  cases opcode <;> rfl

def cDataOps {Label : Type} [DecidableEq Label] (host : IA64HelperEmitters.Host)
    (abi : Abi) (site : Nat) (opcode : HelperOpcode) (dst a b : Fin 128) (imm : Word) :
    List (GenericIR Label) :=
  if dst.val = 0 then []
  else
    let (kind, sel) := cSelector opcode
    (cHelper host abi site kind sel a b imm).map .generic ++
      moveIR (.gr dst) (.simdResult site)

def dataOps {Label : Type} (abi : Abi) (site : Nat) (opcode : HelperOpcode)
    (dst a b : Fin 128) (imm : Word) : List (GenericIR Label) :=
  if dst.val = 0 then []
  else
    let (kind, sel) := selector opcode
    (helper abi site kind sel a b imm).map .generic ++ [.movI64 (.gr dst) (.simdResult site)]

theorem dataEmission {Label : Type} [DecidableEq Label] (host : IA64HelperEmitters.Host)
    (abi : Abi) (site : Nat) (opcode : HelperOpcode) (dst a b : Fin 128) (imm : Word) :
    cDataOps (Label := Label) host abi site opcode dst a b imm = dataOps abi site opcode dst a b imm := by
  simp [cDataOps, dataOps, helperEmission, selectorEmission, moveIR]

def cPairHelper (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (sum : Bool) (a b : Fin 128) : List Operation :=
  let wrapper := if sum then IA64HelperEmitters.compiled_simd_sum host
    else IA64HelperEmitters.compiled_simd_psad1 host
  let handles := [Ref.simdResult site, cGrSrc a, cGrSrc b]
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map operand).toList (wrapper.inputs.map operand) wrapper.metadata

def pairHelper (abi : Abi) (site : Nat) (sum : Bool) (a b : Fin 128) : List Operation :=
  let name := if sum then "simd_sum" else "simd_psad1"
  appendCall abi site [⟨.i64, .simdResult site⟩] [⟨.i64, cGrSrc a⟩, ⟨.i64, cGrSrc b⟩]
    ⟨"helper_info_" ++ name, "helper_" ++ name, "uint64_t (uint64_t, uint64_t)", name, 292, 5⟩

theorem pairHelperPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (sum : Bool) (a b : Fin 128) :
    cPairHelper host abi site sum a b = pairHelper abi site sum a b := by
  cases host <;> cases sum <;> simp only [cPairHelper, callPublication] <;> rfl

def cPairData {Label : Type} [DecidableEq Label] (host : IA64HelperEmitters.Host) (abi : Abi)
    (site : Nat) (sum : Bool) (dst a b : Fin 128) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    (cPairHelper host abi site sum a b).map .generic ++ moveIR (.gr dst) (.simdResult site)

def pairData {Label : Type} (abi : Abi) (site : Nat) (sum : Bool) (dst a b : Fin 128) :
    List (GenericIR Label) :=
  if dst.val = 0 then [] else
    (pairHelper abi site sum a b).map .generic ++ [.movI64 (.gr dst) (.simdResult site)]

theorem pairDataPublication {Label : Type} [DecidableEq Label] (host : IA64HelperEmitters.Host)
    (abi : Abi) (site : Nat) (sum : Bool) (dst a b : Fin 128) :
    cPairData (Label := Label) host abi site sum dst a b = pairData abi site sum dst a b := by
  simp [cPairData, pairData, pairHelperPublication, moveIR]

end IA64Simd.Emission
