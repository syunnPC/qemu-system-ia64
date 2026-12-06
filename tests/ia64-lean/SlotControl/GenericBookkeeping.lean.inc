/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64GenericBookkeeping

abbrev Word := BitVec 64

-- Storage names identify the bound offsetof fields. Labels and temporaries
-- are symbolic identities rather than allocator indices.
inductive Field where
  | applicationRegister (index : BitVec 7) | controlRegister (index : BitVec 7)
  | iipa | isr | savedPsr | savedSuppression | groupStart | faultSlot | loopCount
  deriving DecidableEq

inductive TcgValue (Label : Type) where
  | psr | ip | pr (index : Fin 64)
  | nat (word : Fin 2)
  | gr (reg : Fin 128) | br (reg : Fin 8)
  | simdResult (site : Nat)
  | systemRead (site : Nat) | systemIndex64 (site : Nat)
  | simdTemporary (site ordinal : Nat)
  | packedPr (site : Nat) | regionRead (site : Nat) | statusMask (site : Nat) | dirty (word : Fin 2)
  | guard (label : Label)
  | branchDecision (site : Nat)
  | suppression (site : Nat)
  | branchTarget (site : Nat) | savedTrapPsr (site : Nat) | selfBudget | loopCount (site : Nat) | fillResult (site : Nat)
  | literal (value : Word)
  deriving DecidableEq

inductive GenericIR (Label : Type) where
  | movI64 (dst src : TcgValue Label)
  | addI64 (dst left right : TcgValue Label)
  | subI64 (dst left right : TcgValue Label)
  | mulI64 (dst left right : TcgValue Label)
  | notI64 (dst src : TcgValue Label)
  | bswap64I64 (dst src : TcgValue Label) (flags : Nat)
  | depositI64 (dst high low : TcgValue Label) (offset length : Nat)
  | andI64 (dst left right : TcgValue Label)
  | orI64 (dst left right : TcgValue Label)
  | xorI64 (dst left right : TcgValue Label)
  | extractI64 (dst src : TcgValue Label) (offset length : Nat)
  | shlI64 (dst src : TcgValue Label) (amount : Nat)
  | shrI64 (dst src : TcgValue Label) (amount : Nat)
  | extrlI64I32 (dst : Label) (src : TcgValue Label)
  | stTempI32 (src : Label) (field : Field)
  | ldI64 (dst : TcgValue Label) (field : Field)
  | stI64 (src : TcgValue Label) (field : Field)
  | stI32 (src : BitVec 32) (field : Field)
  | st8I32 (src : BitVec 32) (field : Field)
  | andI32 (dst src : IA64GenericTail.Ref) (mask : BitVec 32)
  | extractI32 (dst src : IA64GenericTail.Ref) (offset length : Nat)
  | brcondI32 (nonzero : Bool) (arg : IA64GenericTail.Ref) (value : BitVec 32) (target : Label)
  | brcondI64 (nonzero : Bool) (arg : TcgValue Label) (value : Word) (target : Label)
  | brcondLtuI64 (arg : TcgValue Label) (value : Word) (target : Label)
  | setLabel (label : Label)
  | brToPriorLabel (label : Label)
  | ld8uCfmSofI32 (site : Nat)
  | brcondSofGtuI32 (cached : Bool) (site : Nat) (threshold : BitVec 32) (label : Label)
  | brcondTestEqI64 (arg : TcgValue Label) (mask : Word) (label : Label)
  | mb (typeTag : Nat) (mask : BitVec 8)
  | generic (op : IA64GenericTail.Operation)
  deriving DecidableEq

variable {Label : Type} [DecidableEq Label]

def moveIR (dst src : TcgValue Label) : List (GenericIR Label) :=
  if dst = src then [] else [.movI64 dst src]

def andIR (dst src : TcgValue Label) (mask : Word) : List (GenericIR Label) :=
  if mask = 0 then moveIR dst (.literal 0)
  else if mask = -1 then moveIR dst src
  else [.andI64 dst src (.literal mask)]

/-- For these masks the common ANDI generator reaches AND without asking
    whether a low-contiguous extract is supported. -/
def plainAndMask (mask : Word) : Prop :=
  mask ≠ 0 ∧ mask ≠ -1 ∧ mask &&& (mask + 1) ≠ 0

theorem andIR_plain (dst src : TcgValue Label) (mask : Word) (plain : plainAndMask mask) :
    andIR dst src mask = [.andI64 dst src (.literal mask)] := by
  rw [andIR, if_neg plain.1, if_neg plain.2.1]

def orIR (dst src : TcgValue Label) (mask : Word) : List (GenericIR Label) :=
  if mask = -1 then moveIR dst (.literal (-1))
  else if mask = 0 then moveIR dst src
  else [.orI64 dst src (.literal mask)]

def xorIR (dst src : TcgValue Label) (mask : Word) : List (GenericIR Label) :=
  if mask = 0 then moveIR dst src
  else [.xorI64 dst src (.literal mask)]

end IA64GenericBookkeeping
