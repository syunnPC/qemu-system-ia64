/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.WideNative

open ScalarPublication
open IA64GenericTail (Abi Operand Ref Operation)
open IA64HelperEmitters (Host Metadata)

inductive Lane where
  | low | high
  deriving DecidableEq

inductive Op where
  | ordering (op : ScalarPublication.Op)
  | qemuLd2 (lo hi : Lane) (descriptor : BitVec 32)
  | qemuSt2 (lo hi : Lane) (swapped : Bool) (descriptor : BitVec 32)
  | swap (value : Lane) (staged : Bool) (op : SwapOp)
  | call (op : Operation)
  | pluginLow
  | pluginHigh
  | pluginCallback (descriptor : BitVec 32)
  deriving DecidableEq

structure Caps where
  directI128 : Bool
  scalar : Options

def descriptor (c : Caps) : BitVec 32 :=
  let o := c.scalar
  let mo := 4 ||| (if o.guestBig != o.hostBig then 0x10 else 0 : BitVec 32)
  if o.parallel then mo else (mo &&& ~~~0xe00#32) ||| 0xa00

def expectedDescriptor (c : Caps) : BitVec 32 :=
  let o := c.scalar
  (if o.parallel then 0 else 0xa00) + (if o.guestBig != o.hostBig then 20 else 4)

theorem descriptorMatches (c : Caps) : descriptor c = expectedDescriptor c := by
  cases p : c.scalar.parallel <;> cases e : c.scalar.guestBig != c.scalar.hostBig <;>
    simp [descriptor, expectedDescriptor, p, e] <;> rfl

def pairRef : Lane → Ref
  | .low => .atomicOperand 56
  | .high => .atomicOperand 57

def subTemps (big : Bool) : List Operand :=
  let cell := fun l => (⟨.i64, pairRef l⟩ : Operand)
  if big then [cell .high, cell .low] else [cell .low, cell .high]

def ldInfo : Metadata :=
  IA64HelperEmitters.expectedMetadata ⟨"ld_i128", .i128, [.env, .i64, .i32], 2⟩

def stInfo : Metadata :=
  IA64HelperEmitters.expectedMetadata ⟨"st_i128", .noResult, [.env, .i64, .i128, .i32], 2⟩

abbrev Call := Nat → List Operand → List Operand → Metadata → List Operation

def scalarCall (call : Call) (site : Nat) (load : Bool) (address : Ref)
    (oi : BitVec 32) (big : Bool) : List Op :=
  let common : List Operand := [⟨.ptr, .env⟩, ⟨.i64, address⟩]
  let encoded : Operand := ⟨.i32, .i32 oi⟩
  let words := subTemps big
  if load then (call site words (common ++ [encoded]) ldInfo).map .call
  else (call site [] (common ++ words ++ [encoded]) stInfo).map .call

def swapped (staged : Bool) (caps : SwapCaps) : List Op :=
  let word := fun l => (swapFragment .w8 (!staged) caps).map (Op.swap l staged)
  word .high ++ word .low

def rawPair (load swap : Bool) (oi : BitVec 32) (c : Caps) : List Op :=
  if swap then
    if load then [.qemuLd2 .high .low oi] ++ swapped false c.scalar.swap
    else swapped true c.scalar.swap ++ [.qemuSt2 .high .low true oi]
  else if load then [.qemuLd2 .low .high oi] else [.qemuSt2 .low .high false oi]

def pluginOps (load : Bool) (oi : BitVec 32) (c : Caps) : List Op :=
  if c.scalar.plugin then
    [.pluginLow, .pluginHigh, .pluginCallback (oi ||| ((if load then 1 else 2) <<< 16))]
  else []

def cMemory (abi : Abi) (site : Nat) (load : Bool) (addr : Ref) (c : Caps) : List Op :=
  let original := descriptor c
  let raw := memopIdx original c.scalar.mmu
  let swap := original.getLsbD 4 && !c.scalar.memorySwap
  let actual := memopIdx (if swap then original &&& ~~~0x10#32 else original) c.scalar.mmu
  (reqMO load c.scalar).map .ordering ++
    (if c.directI128 then rawPair load swap actual c
      else scalarCall (IA64GenericTail.cAppendCall abi) site load addr raw c.scalar.hostBig) ++
    pluginOps load raw c

def memoryIR (abi : Abi) (site : Nat) (load : Bool) (addr : Ref) (c : Caps) : List Op :=
  let original := expectedDescriptor c
  let raw := (original <<< 5) ||| c.scalar.mmu.zeroExtend 32
  let swap := original.getLsbD 4 && !c.scalar.memorySwap
  let actual := (if swap then original &&& 0xffffffef else original) <<< 5 ||| c.scalar.mmu.zeroExtend 32
  (reqMO load c.scalar).map .ordering ++
    (if c.directI128 then rawPair load swap actual c
      else scalarCall (IA64GenericTail.appendCall abi) site load addr raw c.scalar.hostBig) ++
    pluginOps load raw c

theorem memoryMatches (abi : Abi) (site : Nat) (load : Bool) (addr : Ref) (c : Caps) :
    cMemory abi site load addr c = memoryIR abi site load addr c := by
  have calls : IA64GenericTail.cAppendCall abi = IA64GenericTail.appendCall abi := by
    funext s outputs inputs meta
    exact IA64GenericTail.callPublication _ _ _ _ _
  simp only [cMemory, memoryIR, descriptorMatches, calls, memopIdx]
  rfl

end TcgMemory.WideNative
