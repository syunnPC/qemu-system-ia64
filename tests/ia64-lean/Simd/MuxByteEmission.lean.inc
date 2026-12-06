/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64GenericTail (Word)
open IA64GenericBookkeeping (GenericIR TcgValue andIR moveIR)

inductive BytePermutation where
  | mix | shuffle | alternate
  deriving DecidableEq

def permutationIndices : BytePermutation → List Nat
  | .mix => [0, 4, 2, 6, 1, 5, 3, 7]
  | .shuffle => [0, 4, 1, 5, 2, 6, 3, 7]
  | .alternate => [0, 2, 4, 6, 1, 3, 5, 7]

def cByteMask (form : BytePermutation) (shift : Int) : Word :=
  (List.range 8).foldl (fun prev (lane : Nat) =>
    if Int.ofNat lane - Int.ofNat (permutationIndices form)[lane]! = shift then
      prev ||| (0xff#64 <<< BitVec.ofNat 64 (lane * 8))
    else prev) 0

def cByteSchedule (form : BytePermutation) : List (Int × Word) :=
  (List.range 15).filterMap fun (slot : Nat) =>
    let shift := Int.ofNat slot - 7
    let mask := cByteMask form shift
    if mask = 0 then none else some (shift, mask)

def byteSchedule : BytePermutation → List (Int × Word)
  | .mix => [(-3, 0xff00ff00), (0, 0xff00ff0000ff00ff), (3, 0x00ff00ff00000000)]
  | .shuffle => [(-3, 0xff00), (-2, 0xff000000), (-1, 0xff0000000000),
      (0, 0xff000000000000ff), (1, 0xff0000), (2, 0xff00000000), (3, 0xff000000000000)]
  | .alternate => [(-3, 0xff000000), (-2, 0xff0000), (-1, 0xff00),
      (0, 0xff000000000000ff), (1, 0xff000000000000), (2, 0xff0000000000), (3, 0xff00000000)]

theorem byteSchedulePublication (form : BytePermutation) :
    cByteSchedule form = byteSchedule form := by
  cases form <;> decide

def swapStep {Label : Type} (bits : Nat) (out input moving masked maskValue : TcgValue Label)
    (mask : Word) : List (GenericIR Label) :=
  [.movI64 maskValue (.literal mask), .shrI64 moving input bits,
   .andI64 masked input maskValue, .andI64 moving moving maskValue,
   .shlI64 masked masked bits, .orI64 out moving masked]

def cSwapBytes {Label : Type} (site : Nat) (native : Bool) (input : TcgValue Label) :
    List (GenericIR Label) :=
  let out : TcgValue Label := .simdResult site
  if native then [.bswap64I64 out input 0] else
    let t0 : TcgValue Label := .simdTemporary site 0
    let t1 : TcgValue Label := .simdTemporary site 1
    let t2 : TcgValue Label := .simdTemporary site 2
    swapStep 8 out input t0 t1 t2 0x00ff00ff00ff00ff ++
      swapStep 16 out out t0 t1 t2 0x0000ffff0000ffff ++
      [.shrI64 t0 out 32, .shlI64 t1 out 32, .orI64 out t0 t1]

def swapBytes {Label : Type} (site : Nat) (native : Bool) (input : TcgValue Label) :
    List (GenericIR Label) :=
  let result := TcgValue.simdResult site
  let left := TcgValue.simdTemporary site 0
  let right := TcgValue.simdTemporary site 1
  let mask := TcgValue.simdTemporary site 2
  if native then [.bswap64I64 result input 0] else
    [.movI64 mask (.literal 0x00ff00ff00ff00ff), .shrI64 left input 8,
     .andI64 right input mask, .andI64 left left mask, .shlI64 right right 8,
     .orI64 result left right,
     .movI64 mask (.literal 0x0000ffff0000ffff), .shrI64 left result 16,
     .andI64 right result mask, .andI64 left left mask, .shlI64 right right 16,
     .orI64 result left right, .shrI64 left result 32, .shlI64 right result 32,
     .orI64 result left right]

theorem swapBytesPublication {Label : Type} (site : Nat) (native : Bool) (input : TcgValue Label) :
    cSwapBytes site native input = swapBytes site native input := by
  cases native <;> rfl

def byteShift (delta : Int) : LaneShift :=
  if delta < 0 then .right ((-delta).toNat * 8)
  else if delta = 0 then .copy else .left (delta.toNat * 8)

def cByteBlock {Label : Type} [DecidableEq Label] (site : Nat) (input : TcgValue Label)
    (steps : List (Int × Word)) : List (GenericIR Label) :=
  steps.zipIdx.flatMap fun ((delta, mask), idx) =>
    let tmp : TcgValue Label := .simdTemporary site 0
    let out : TcgValue Label := .simdResult site
    [muxTransfer (byteShift delta) tmp input] ++ andIR tmp tmp mask ++
      (if idx = 0 then moveIR out tmp else [.orI64 out out tmp])

def byteBlock {Label : Type} (site : Nat) (input : TcgValue Label)
    (steps : List (Int × Word)) : List (GenericIR Label) :=
  steps.zipIdx.flatMap fun ((delta, mask), idx) =>
    let part : TcgValue Label := .simdTemporary site 0
    let result : TcgValue Label := .simdResult site
    let commit := if idx = 0 then GenericIR.movI64 result part else .orI64 result result part
    [muxTransfer (byteShift delta) part input, .andI64 part part (.literal mask), commit]

theorem byteBlockPublication {Label : Type} [DecidableEq Label] (site : Nat) (input : TcgValue Label)
    (form : BytePermutation) :
    cByteBlock site input (cByteSchedule form) = byteBlock site input (byteSchedule form) := by
  rw [byteSchedulePublication]
  cases form <;> rfl

inductive MuxByteMode where
  | broadcast | permutation (kind : BytePermutation) | reverse
  deriving DecidableEq

def muxByteMode (imm : BitVec 4) : Option MuxByteMode :=
  if imm = 0 then some .broadcast
  else if imm = 8 then some (.permutation .mix)
  else if imm = 9 then some (.permutation .shuffle)
  else if imm = 10 then some (.permutation .alternate)
  else if imm = 11 then some .reverse
  else none

theorem muxByteModeTotal (imm : BitVec 4) (legal : imm = 0 ∨ (8 ≤ imm ∧ imm ≤ 11)) :
    (muxByteMode imm).isSome = true := by
  have values : imm = 0 ∨ imm = 8 ∨ imm = 9 ∨ imm = 10 ∨ imm = 11 := by bv_decide
  rcases values with rfl | rfl | rfl | rfl | rfl <;> decide

def cMux1 {Label : Type} [DecidableEq Label] (site : Nat) (extract8 swap : Bool)
    (mode : MuxByteMode) (dst src : Fin 128) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let input := registerValue src
    let result : TcgValue Label := .simdResult site
    let code := match mode with
      | .broadcast =>
        (if extract8 then [.extractI64 result input 0 8] else andIR result input 0xff) ++
          [.mulI64 result result (.literal 0x0101010101010101)]
      | .permutation form => cByteBlock site input (cByteSchedule form)
      | .reverse => cSwapBytes site swap input
    code ++ moveIR (.gr dst) result

def mux1 {Label : Type} (site : Nat) (extract8 swap : Bool) (mode : MuxByteMode)
    (dst src : Fin 128) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let input := registerValue src
    let result : TcgValue Label := .simdResult site
    let code := match mode with
      | .broadcast =>
        let select := if extract8 then GenericIR.extractI64 result input 0 8
          else .andI64 result input (.literal 0xff)
        [select, .mulI64 result result (.literal 0x0101010101010101)]
      | .permutation form => byteBlock site input (byteSchedule form)
      | .reverse => swapBytes site swap input
    code ++ [.movI64 (.gr dst) result]

theorem mux1DataPublication {Label : Type} [DecidableEq Label] (site : Nat) (extract8 swap : Bool)
    (mode : MuxByteMode) (dst src : Fin 128) :
    cMux1 (Label := Label) site extract8 swap mode dst src = mux1 site extract8 swap mode dst src := by
  cases mode <;> cases extract8 <;>
    simp [cMux1, mux1, andIR, byteBlockPublication, swapBytesPublication, moveIR]

end IA64Simd.Emission
