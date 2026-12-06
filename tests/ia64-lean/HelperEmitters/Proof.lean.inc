/- SPDX-License-Identifier: GPL-2.0-or-later -/
import Std

namespace IA64HelperEmitters

inductive Host where
  | amd64 | aarch64

inductive CType where
  | noResult | noReturn | i32 | i64 | i128 | env | ptr | cptr | targetLong
  deriving DecidableEq

inductive TempKind where
  | i32 | i64 | i128 | ptr
  deriving DecidableEq

def cTypeName : CType → String
  | .noResult | .noReturn => "void"
  | .i32 => "uint32_t"
  | .i64 => "uint64_t"
  | .i128 => "Int128"
  | .env => "CPUArchState *"
  | .ptr => "void *"
  | .cptr => "const void *"
  | .targetLong => "target_ulong"

def tempType : CType → Option TempKind
  | .noResult | .noReturn => none
  | .i32 => some .i32
  | .i64 | .targetLong => some .i64
  | .i128 => some .i128
  | .env | .ptr | .cptr => some .ptr

def typeCode : CType → Nat
  | .noResult | .noReturn => 0
  | .i32 => 2
  | .i64 | .targetLong => 4
  | .env | .ptr | .cptr => 6
  | .i128 => 7

structure Declaration where
  label : String
  result : CType
  args : List CType
  flags : Nat

structure Metadata where
  record : String
  function : String
  prototype : String
  label : String
  typeMask : Nat
  flags : Nat
  deriving DecidableEq

structure Operand where
  parameter : Nat
  conversion : TempKind
  deriving DecidableEq

structure Wrapper where
  arity : Nat
  targetMetadata : String
  passedMetadata : String
  parameterTypes : List TempKind
  result : Option Operand
  inputs : List Operand
  metadata : Metadata
  deriving DecidableEq

def expectedMetadata (declaration : Declaration) : Metadata :=
  let params := if declaration.args.isEmpty then "void"
    else String.intercalate ", " (declaration.args.map cTypeName)
  let separator := match declaration.result with
    | .ptr | .cptr | .env => "("
    | _ => " ("
  let prototype := cTypeName declaration.result ++ separator ++ params ++ ")" ++
    (if declaration.result = .noReturn then " __attribute__((noreturn))" else "")
  let tags := (declaration.result :: declaration.args).zipIdx
  let mask := tags.foldl (fun total (type, index) => total ||| (typeCode type <<< (index * 3))) 0
  let flags := declaration.flags ||| (if declaration.result = .noReturn then 8 else 0)
  ⟨"helper_info_" ++ declaration.label, "helper_" ++ declaration.label, prototype,
    declaration.label, mask, flags⟩

def expected (declaration : Declaration) : Wrapper :=
  let result := (tempType declaration.result).map (Operand.mk 0)
  let firstArg := if result.isSome then 1 else 0
  let args := declaration.args.zipIdx.filterMap fun (type, index) =>
    (tempType type).map (Operand.mk (firstArg + index))
  let metadata := expectedMetadata declaration
  ⟨declaration.args.length, metadata.record, metadata.record,
    (declaration.result :: declaration.args).filterMap tempType,
    result, args, metadata⟩

structure TempPointer where
  address : BitVec 64
  storageType : TempKind

structure Call where
  arity : Nat
  readFunctionFrom : String
  passMetadataAddress : String
  metadata : Metadata
  output : Option TempPointer
  inputs : List TempPointer

-- The handle-to-temp conversions are pure and use the same base. Inputs
-- represent offsets of valid TCG temporaries in the initialized context.
-- The Call boundary precedes callN's host layout, publication and execution.
def emit {State : Type} (wrapper : Wrapper) (base : BitVec 64)
    (handles : Nat → BitVec 64) (callN : Call → State → State) (state : State) : State :=
  let toTemp := fun operand : Operand =>
    TempPointer.mk (base + handles operand.parameter) operand.conversion
  callN ⟨wrapper.arity, wrapper.targetMetadata, wrapper.passedMetadata, wrapper.metadata,
         wrapper.result.map toTemp, wrapper.inputs.map toTemp⟩ state

theorem allInputs (declaration : Declaration) (amd64 aarch64 : Wrapper)
    (amdMatches : amd64 = expected declaration) (armMatches : aarch64 = expected declaration)
    (host : Host) {State : Type} (base : BitVec 64) (handles : Nat → BitVec 64)
    (callN : Call → State → State) (state : State) :
    emit (match host with | .amd64 => amd64 | .aarch64 => aarch64)
       base handles callN state =
    emit (expected declaration) base handles callN state := by
  cases host <;> simp [amdMatches, armMatches]

end IA64HelperEmitters
