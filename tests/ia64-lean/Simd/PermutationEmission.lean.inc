/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

open IA64GenericTail (Word)
open IA64GenericBookkeeping (GenericIR TcgValue andIR moveIR plainAndMask andIR_plain)

inductive LaneWidth where
  | byte | halfword | word
  deriving DecidableEq

def LaneWidth.bits : LaneWidth → Nat
  | .byte => 8
  | .halfword => 16
  | .word => 32

def lowLaneMask : LaneWidth → Word
  | .byte => 0x00ff00ff00ff00ff
  | .halfword => 0x0000ffff0000ffff
  | .word => 0x00000000ffffffff

def cPermutationAnd {Label : Type} [DecidableEq Label] (canExtract32 : Bool)
    (target source : TcgValue Label) (mask : Word) : List (GenericIR Label) :=
  if mask == 0xffffffff#64 && canExtract32 then [.extractI64 target source 0 32]
  else andIR target source mask

def maskLowLanes {Label : Type} (width : LaneWidth) (canExtract32 : Bool)
    (target source : TcgValue Label) : List (GenericIR Label) :=
  if width == .word && canExtract32 then [.extractI64 target source 0 32]
  else [.andI64 target source (.literal (lowLaneMask width))]

theorem lowLaneMaskPublication {Label : Type} [DecidableEq Label] (width : LaneWidth)
    (canExtract32 : Bool) (target source : TcgValue Label) :
    cPermutationAnd canExtract32 target source (lowLaneMask width) =
      maskLowLanes width canExtract32 target source := by
  cases width <;> cases canExtract32 <;> rfl

def cMix {Label : Type} [DecidableEq Label] (site : Nat) (width : LaneWidth) (left extract32 : Bool)
    (dst a b : Fin 128) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let tmp : TcgValue Label := .simdTemporary site 0
    let result : TcgValue Label := .simdResult site
    let mask := lowLaneMask width
    let code := if left then
      andIR result (registerValue a) (~~~ mask) ++ [.shrI64 tmp (registerValue b) width.bits] ++
        cPermutationAnd extract32 tmp tmp mask
      else [.shlI64 tmp (registerValue a) width.bits] ++ andIR tmp tmp (~~~ mask) ++
        cPermutationAnd extract32 result (registerValue b) mask
    code ++ [.orI64 result result tmp] ++ moveIR (.gr dst) result

def mix {Label : Type} (site : Nat) (width : LaneWidth) (left extract32 : Bool)
    (dst a b : Fin 128) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let tmp : TcgValue Label := .simdTemporary site 0
    let result : TcgValue Label := .simdResult site
    let mask : TcgValue Label := .literal (~~~ (lowLaneMask width))
    let select := if left then
      [.andI64 result (registerValue a) mask, .shrI64 tmp (registerValue b) width.bits] ++
        maskLowLanes width extract32 tmp tmp
      else
        [.shlI64 tmp (registerValue a) width.bits, .andI64 tmp tmp mask] ++
          maskLowLanes width extract32 result (registerValue b)
    select ++ [.orI64 result result tmp, .movI64 (.gr dst) result]

theorem mixPublication {Label : Type} [DecidableEq Label] (site : Nat) (width : LaneWidth)
    (left extract32 : Bool) (dst a b : Fin 128) :
    cMix (Label := Label) site width left extract32 dst a b = mix site width left extract32 dst a b := by
  have mask : plainAndMask (~~~ (lowLaneMask width)) := by
    cases width <;> unfold plainAndMask <;> decide
  simp [cMix, mix, andIR_plain _ _ _ mask, lowLaneMaskPublication, moveIR, List.append_assoc]

def cSelectHalf {Label : Type} [DecidableEq Label] (low extract32 : Bool)
    (dst src : TcgValue Label) : List (GenericIR Label) :=
  if low then cPermutationAnd extract32 dst src 0xffffffff else [.shrI64 dst src 32]

def selectHalf {Label : Type} (low extract32 : Bool)
    (dst src : TcgValue Label) : List (GenericIR Label) :=
  if low then maskLowLanes .word extract32 dst src else [.shrI64 dst src 32]

def cSpread {Label : Type} [DecidableEq Label] (width : LaneWidth) (part tmp : TcgValue Label) :
    List (GenericIR Label) :=
  let high := if width.bits ≤ 16 then
    [.shlI64 tmp part 16, .orI64 part part tmp] ++ andIR part part 0x0000ffff0000ffff else []
  let low := if width.bits = 8 then
    [.shlI64 tmp part 8, .orI64 part part tmp] ++ andIR part part 0x00ff00ff00ff00ff else []
  high ++ low

def spread {Label : Type} (width : LaneWidth) (part tmp : TcgValue Label) :
    List (GenericIR Label) :=
  let expand (step : Nat) (w : LaneWidth) :=
    [GenericIR.shlI64 tmp part step, .orI64 part part tmp, .andI64 part part (.literal (lowLaneMask w))]
  match width with
  | .word => []
  | .halfword => expand 16 .halfword
  | .byte => expand 16 .halfword ++ expand 8 .byte

theorem spreadPublication {Label : Type} [DecidableEq Label] (width : LaneWidth)
    (part tmp : TcgValue Label) : cSpread width part tmp = spread width part tmp := by
  cases width <;> rfl

def cUnpack {Label : Type} [DecidableEq Label] (site : Nat) (width : LaneWidth) (low extract32 : Bool)
    (dst a b : Fin 128) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let left : TcgValue Label := .simdTemporary site 0
    let right : TcgValue Label := .simdTemporary site 1
    let shifted : TcgValue Label := .simdTemporary site 2
    let result : TcgValue Label := .simdResult site
    cSelectHalf low extract32 left (registerValue a) ++
      cSelectHalf low extract32 right (registerValue b) ++
      [left, right].flatMap (fun part => cSpread width part shifted) ++
      [.shlI64 left left width.bits, .orI64 result left right] ++ moveIR (.gr dst) result

def unpack {Label : Type} (site : Nat) (width : LaneWidth) (low extract32 : Bool)
    (dst a b : Fin 128) : List (GenericIR Label) :=
  if dst.val = 0 then [] else
    let left : TcgValue Label := .simdTemporary site 0
    let right : TcgValue Label := .simdTemporary site 1
    let shifted : TcgValue Label := .simdTemporary site 2
    let result : TcgValue Label := .simdResult site
    selectHalf low extract32 left (registerValue a) ++ selectHalf low extract32 right (registerValue b) ++
      spread width left shifted ++ spread width right shifted ++
      [.shlI64 left left width.bits, .orI64 result left right, .movI64 (.gr dst) result]

theorem unpackPublication {Label : Type} [DecidableEq Label] (site : Nat)
    (width : LaneWidth) (low extract32 : Bool) (dst a b : Fin 128) :
    cUnpack (Label := Label) site width low extract32 dst a b = unpack site width low extract32 dst a b := by
  have half (dst src : TcgValue Label) : cSelectHalf low extract32 dst src = selectHalf low extract32 dst src := by
    change (if low then cPermutationAnd extract32 dst src (lowLaneMask .word) else _) = _
    simp [selectHalf, lowLaneMaskPublication]
  simp [cUnpack, unpack, half, spreadPublication, moveIR, List.append_assoc]

end IA64Simd.Emission
