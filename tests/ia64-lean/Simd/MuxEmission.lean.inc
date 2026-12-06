/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64GenericTail (Word)
open IA64GenericBookkeeping (GenericIR TcgValue andIR moveIR)

inductive LaneShift where
  | copy | left (bits : Nat) | right (bits : Nat)
  deriving DecidableEq

def cMuxShift (src dst : Fin 4) : LaneShift :=
  let shift := ((src.val : Int) - (dst.val : Int)) * 16
  if shift > 0 then .right shift.toNat
  else if shift < 0 then .left (-shift).toNat
  else .copy

def muxShift (src dst : Fin 4) : LaneShift :=
  if dst.val < src.val then .right ((src.val - dst.val) * 16)
  else if src.val < dst.val then .left ((dst.val - src.val) * 16)
  else .copy

theorem muxShiftPublication : ∀ src dst : Fin 4, cMuxShift src dst = muxShift src dst := by
  decide

def low16 {Label : Type} (available : Bool) (dst src : TcgValue Label) : List (GenericIR Label) :=
  if available then [.extractI64 dst src 0 16]
  else [.andI64 dst src (.literal 0xffff)]

def cLow16 {Label : Type} [DecidableEq Label] (available : Bool) (dst src : TcgValue Label) :
    List (GenericIR Label) :=
  if available then [.extractI64 dst src 0 16] else andIR dst src 0xffff

theorem low16Publication {Label : Type} [DecidableEq Label] (available : Bool)
    (dst src : TcgValue Label) : cLow16 available dst src = low16 available dst src := by
  cases available <;> rfl

def muxSource (imm : BitVec 8) (lane : Fin 4) : Fin 4 :=
  (imm.extractLsb' (lane.val * 2) 2).toFin

def muxTransfer {Label : Type} (shift : LaneShift) (dst src : TcgValue Label) : GenericIR Label :=
  match shift with
  | .copy => .movI64 dst src
  | .left bits => .shlI64 dst src bits
  | .right bits => .shrI64 dst src bits

def cMuxLane {Label : Type} [DecidableEq Label] (site : Nat) (extract16 : Bool)
    (src : TcgValue Label) (imm : BitVec 8) (lane : Fin 4) : List (GenericIR Label) :=
  let tmp : TcgValue Label := .simdTemporary site lane.val
  let out : TcgValue Label := .simdResult site
  let prep := muxTransfer (cMuxShift (muxSource imm lane) lane) tmp src
  let mask := if lane.val = 0 then cLow16 extract16 tmp tmp
    else andIR tmp tmp (0xffff#64 <<< BitVec.ofNat 64 (16 * lane.val))
  let write := if lane.val = 0 then moveIR out tmp else [.orI64 out out tmp]
  [prep] ++ mask ++ write

def muxLane {Label : Type} (site : Nat) (extract16 : Bool) (src : TcgValue Label)
    (imm : BitVec 8) (lane : Fin 4) : List (GenericIR Label) :=
  let masked : TcgValue Label := .simdTemporary site lane.val
  let result : TcgValue Label := .simdResult site
  let prep := muxTransfer (muxShift (muxSource imm lane) lane) masked src
  if lane.val = 0 then prep :: low16 extract16 masked masked ++ [.movI64 result masked]
  else [prep, .andI64 masked masked (.literal (0xffff#64 <<< BitVec.ofNat 64 (16 * lane.val))),
    .orI64 result result masked]

theorem muxLanePublication {Label : Type} [DecidableEq Label] (site : Nat) (extract16 : Bool)
    (src : TcgValue Label) (imm : BitVec 8) (lane : Fin 4) :
    cMuxLane site extract16 src imm lane = muxLane site extract16 src imm lane := by
  have valid : ∀ j : Fin 4, j.val ≠ 0 →
      IA64GenericBookkeeping.plainAndMask (0xffff#64 <<< BitVec.ofNat 64 (16 * j.val)) := by
    unfold IA64GenericBookkeeping.plainAndMask
    decide
  by_cases zero : lane.val = 0
  · simp [cMuxLane, muxLane, zero, muxShiftPublication, low16Publication, moveIR]
  · simp only [cMuxLane, muxLane, zero, if_false, muxShiftPublication,
      IA64GenericBookkeeping.andIR_plain _ _ _ (valid lane zero), List.cons_append,
      List.nil_append]

def cMux2 {Label : Type} [DecidableEq Label] (site : Nat) (extract16 : Bool)
    (dst a : Fin 128) (immediate : Word) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let imm := immediate.setWidth 8
    let input := registerValue a
    let first := muxSource imm 0
    let result : TcgValue Label := .simdResult site
    let compute :=
      if imm = 0xe4 then moveIR result input
      else if imm = BitVec.ofNat 8 (first.val * 0x55) then
        (if first.val = 0 then moveIR result input else [.shrI64 result input (first.val * 16)]) ++
          cLow16 extract16 result result ++ [.mulI64 result result (.literal 0x0001000100010001)]
      else (List.finRange 4).flatMap (cMuxLane site extract16 input imm)
    compute ++ moveIR (.gr dst) result

def mux2 {Label : Type} (site : Nat) (extract16 : Bool) (dst a : Fin 128)
    (immediate : Word) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let code := immediate.setWidth 8
    let input := registerValue a
    let result : TcgValue Label := .simdResult site
    let first := muxSource code 0
    let compute :=
      if code = 0xe4 then [.movI64 result input]
      else if code = BitVec.ofNat 8 (first.val * 0x55) then
        muxTransfer (muxShift first 0) result input :: low16 extract16 result result ++
           [.mulI64 result result (.literal 0x0001000100010001)]
      else (List.finRange 4).flatMap (muxLane site extract16 input code)
    compute ++ [.movI64 (.gr dst) result]

theorem mux2Publication {Label : Type} [DecidableEq Label] (site : Nat) (extract16 : Bool)
    (dst a : Fin 128) (imm : Word) :
    cMux2 (Label := Label) site extract16 dst a imm = mux2 site extract16 dst a imm := by
  have broadcast (first : Fin 4) :
      muxShift first 0 = if first.val = 0 then .copy else .right (first.val * 16) := by
    simp [muxShift, Nat.pos_iff_ne_zero, eq_comm]
  have source (j : Fin 4) :
      muxTransfer (muxShift j 0) (.simdResult site) (registerValue a : TcgValue Label) =
        if j.val = 0 then .movI64 (.simdResult site) (registerValue a)
        else .shrI64 (.simdResult site) (registerValue a) (j.val * 16) := by
    rw [broadcast]
    split <;> rfl
  have distinct : (.simdResult site : TcgValue Label) ≠ registerValue a := by
    unfold registerValue
    split <;> simp
  have schedule :
      cMuxLane site extract16 (registerValue a : TcgValue Label) (imm.setWidth 8) =
      muxLane site extract16 (registerValue a : TcgValue Label) (imm.setWidth 8) :=
    funext (muxLanePublication site extract16 (registerValue a) (imm.setWidth 8))
  simp only [cMux2, mux2, schedule, low16Publication, source]
  by_cases first : (muxSource (imm.setWidth 8) 0).val = 0
  · simp [first, moveIR, distinct]
  · simp [first, moveIR, distinct]

end IA64Simd.Emission
