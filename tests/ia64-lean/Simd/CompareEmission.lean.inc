/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64GenericTail
open IA64GenericBookkeeping (GenericIR TcgValue andIR orIR moveIR plainAndMask andIR_plain)

def cLaneBit (width : LaneWidth) (position : Nat) : Word :=
  (List.range (64 / width.bits)).foldl
    (fun word i => word ||| (1#64 <<< BitVec.ofNat 64 (i * width.bits + position))) 0

def highLaneBits : LaneWidth → Word
  | .byte => 0x8080808080808080
  | .halfword => 0x8000800080008000
  | .word => 0x8000000080000000

def lowLaneBits : LaneWidth → Word
  | .byte => 0x0101010101010101
  | .halfword => 0x0001000100010001
  | .word => 0x0000000100000001

def fullLane : LaneWidth → Word
  | .byte => 0xff
  | .halfword => 0xffff
  | .word => 0xffffffff

theorem laneBits (width : LaneWidth) :
    cLaneBit width (width.bits - 1) = highLaneBits width ∧
      cLaneBit width 0 = lowLaneBits width ∧
      ((1#64 <<< BitVec.ofNat 64 width.bits) - 1) = fullLane width := by
  cases width <;> decide

def cScalarEqual {Label : Type} [DecidableEq Label] (site : Nat) (width : LaneWidth)
    (supportsNot : Bool) (a b : Fin 128) : List (GenericIR Label) :=
  let different : TcgValue Label := .simdTemporary site 0
  let nonzero : TcgValue Label := .simdTemporary site 1
  let hi := cLaneBit width (width.bits - 1)
  let lo := cLaneBit width 0
  [.xorI64 different (registerValue a) (registerValue b)] ++
    orIR nonzero different hi ++
    [.addI64 nonzero nonzero (.literal (-lo)), .orI64 nonzero nonzero different] ++
    (if supportsNot then [.notI64 nonzero nonzero] else [.xorI64 nonzero nonzero (.literal (-1))]) ++
    andIR nonzero nonzero hi ++
    [.shrI64 nonzero nonzero (width.bits - 1),
     .mulI64 (.simdResult site) nonzero (.literal ((1#64 <<< BitVec.ofNat 64 width.bits) - 1))]

def scalarEqual {Label : Type} (site : Nat) (width : LaneWidth) (supportsNot : Bool)
    (a b : Fin 128) : List (GenericIR Label) :=
  let diff : TcgValue Label := .simdTemporary site 0
  let test : TcgValue Label := .simdTemporary site 1
  let hi := TcgValue.literal (highLaneBits width)
  let negate := if supportsNot then GenericIR.notI64 test test
    else .xorI64 test test (.literal (-1))
  [.xorI64 diff (registerValue a) (registerValue b), .orI64 test diff hi,
   .addI64 test test (.literal (-lowLaneBits width)), .orI64 test test diff,
   negate, .andI64 test test hi, .shrI64 test test (width.bits - 1),
   .mulI64 (.simdResult site) test (.literal (fullLane width))]

theorem scalarEqualPublication {Label : Type} [DecidableEq Label] (site : Nat) (width : LaneWidth)
    (supportsNot : Bool) (a b : Fin 128) :
    cScalarEqual (Label := Label) site width supportsNot a b = scalarEqual site width supportsNot a b := by
  cases width <;> cases supportsNot <;> rfl

inductive VecRelation where
  | equal | signedGreater | signedMin | signedMax | unsignedMin | unsignedMax
  deriving DecidableEq

inductive VecSupport where
  | absent | direct | expansion
  deriving DecidableEq

structure VecChoices where
  dup : Bool
  operation : VecSupport
  move : Bool
  supportsNot : Bool

inductive VectorRequest where
  | perform (op : VecRelation) (lanes : LaneWidth)
  deriving DecidableEq

-- The vector temporaries are the V64 pair and result in the translator.
-- Expansion requests carry the same three V64 temporaries as the input
-- call. The guest capability guard makes the generic zero-capability
-- min/max fallback unreachable in this path.
inductive ComparisonOp (Label : Type) where
  | scalar (op : GenericIR Label)
  | dup64 (right : Bool) (input : TcgValue Label)
  | vectorOp (op : VecRelation) (width : LaneWidth)
  | expand (request : VectorRequest)
  | transferToI64 (site : Nat)
  | storeVectorScratch
  | loadVectorScratch (site : Nat)
  deriving DecidableEq

def cVectorCore {Label : Type} (op : VecRelation) (width : LaneWidth)
    (support : VecSupport) : List (ComparisonOp Label) :=
  if support = .direct then [.vectorOp op width]
  else if support = .expansion then [.expand (.perform op width)]
  else []

def vectorCore {Label : Type} (op : VecRelation) (width : LaneWidth)
    (support : VecSupport) : List (ComparisonOp Label) :=
  match support with
  | .direct => [.vectorOp op width]
  | .expansion => [.expand (.perform op width)]
  | .absent => []

theorem vectorCorePublication {Label : Type} (op : VecRelation) (width : LaneWidth) (support : VecSupport) :
    cVectorCore (Label := Label) op width support = vectorCore op width support := by
  cases support <;> rfl

def cCompareOps {Label : Type} [DecidableEq Label] (host : IA64HelperEmitters.Host) (abi : Abi)
    (site : Nat) (width : LaneWidth) (op : VecRelation) (sel : BitVec 32) (caps : VecChoices)
    (dst a b : Fin 128) : List (ComparisonOp Label) :=
  if dst.val = 0 then [] else
    let computation :=
      if caps.dup && caps.operation != .absent then
        [.dup64 false (registerValue a), .dup64 true (registerValue b)] ++
          cVectorCore op width caps.operation ++
          (if caps.move then [.transferToI64 site] else [.storeVectorScratch, .loadVectorScratch site])
      else if op = .equal then (cScalarEqual site width caps.supportsNot a b).map .scalar
      else
        let family := if op = .signedGreater then HelperKind.compare else .extremum
        (cHelper host abi site family sel a b 0).map (.scalar ∘ .generic)
    computation ++ (moveIR (.gr dst) (.simdResult site)).map .scalar

def compareOps {Label : Type} (abi : Abi) (site : Nat) (width : LaneWidth)
    (op : VecRelation) (sel : BitVec 32) (caps : VecChoices)
    (dst a b : Fin 128) : List (ComparisonOp Label) :=
  if dst.val = 0 then [] else
    let copies := [.dup64 false (registerValue a), .dup64 true (registerValue b)]
    let output := if caps.move then [.transferToI64 site] else [.storeVectorScratch, .loadVectorScratch site]
    let fallback := match op with
      | .equal => (scalarEqual site width caps.supportsNot a b).map .scalar
      | .signedGreater => (helper abi site .compare sel a b 0).map (.scalar ∘ .generic)
      | _ => (helper abi site .extremum sel a b 0).map (.scalar ∘ .generic)
    let code :=
      match caps.dup, caps.operation with
      | true, .direct => copies ++ vectorCore op width .direct ++ output
      | true, .expansion => copies ++ vectorCore op width .expansion ++ output
      | _, _ => fallback
    code ++ [.scalar (.movI64 (.gr dst) (.simdResult site))]

theorem compareRequestPublication {Label : Type} [DecidableEq Label] (host : IA64HelperEmitters.Host)
    (abi : Abi) (site : Nat) (width : LaneWidth) (op : VecRelation) (sel : BitVec 32)
    (caps : VecChoices) (dst a b : Fin 128) :
    cCompareOps (Label := Label) host abi site width op sel caps dst a b =
      compareOps abi site width op sel caps dst a b := by
  cases op <;> cases dup : caps.dup <;> cases available : caps.operation <;>
    simp [cCompareOps, compareOps, dup, available, vectorCorePublication, helperEmission,
      scalarEqualPublication, moveIR]

end IA64Simd.Emission
