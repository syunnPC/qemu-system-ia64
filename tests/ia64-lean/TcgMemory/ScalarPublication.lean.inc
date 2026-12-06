/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace TcgMemory.ScalarPublication

inductive Value where
  | operand | result | scratch0 | scratch1 | scratch2
  deriving DecidableEq

inductive SwapOp where
  | mov (dst : Value) (literal : Word)
  | shl (dst src : Value) (shift : Word)
  | shr (dst src : Value) (shift : Word)
  | and (dst left right : Value)
  | andLiteral (dst src : Value) (mask : Word)
  | or (dst left right : Value)
  | extract (dst src : Value) (offset length : Nat)
  | bswap (width : Width) (dst src : Value) (flags : BitVec 8)
  deriving DecidableEq

-- These flags suffice for unsigned IA-64 scalar loads and narrow stores.
structure SwapCaps where
  bswap : Bool
  extract8 : Bool

def cExtend8 (extract : Bool) (dst src : Value) : SwapOp :=
  if extract then .extract dst src 0 8 else .andLiteral dst src 255

def swap16 (load : Bool) (caps : SwapCaps) : List SwapOp :=
  if caps.bswap then [.bswap .w2 .result .operand (if load then 3 else 0)]
  else
    [.shr .scratch0 .operand 8] ++
    (if load then [] else [cExtend8 caps.extract8 .scratch0 .scratch0]) ++
    (if load then [cExtend8 caps.extract8 .scratch1 .operand, .shl .scratch1 .scratch1 8]
     else [.shl .scratch1 .operand 8]) ++
    [.or .result .scratch0 .scratch1]

def swap32 (load : Bool) (caps : SwapCaps) : List SwapOp :=
  if caps.bswap then [.bswap .w4 .result .operand (if load then 3 else 0)]
  else [.shr .scratch0 .operand 8, .andLiteral .scratch1 .operand 0x00ff00ff,
        .andLiteral .scratch0 .scratch0 0x00ff00ff, .shl .scratch1 .scratch1 8,
        .or .result .scratch0 .scratch1, .shl .scratch1 .result 48,
        .shr .scratch0 .result 16, .shr .scratch1 .scratch1 32,
        .or .result .scratch0 .scratch1]

def swap64 (caps : SwapCaps) : List SwapOp :=
  if caps.bswap then [.bswap .w8 .result .operand 0]
  else [.mov .scratch2 0x00ff00ff00ff00ff, .shr .scratch0 .operand 8,
        .and .scratch1 .operand .scratch2, .and .scratch0 .scratch0 .scratch2,
        .shl .scratch1 .scratch1 8, .or .result .scratch0 .scratch1,
        .mov .scratch2 0x0000ffff0000ffff, .shr .scratch0 .result 16,
        .and .scratch1 .result .scratch2, .and .scratch0 .scratch0 .scratch2,
        .shl .scratch1 .scratch1 16, .or .result .scratch0 .scratch1,
        .shr .scratch0 .result 32, .shl .scratch1 .result 32,
        .or .result .scratch0 .scratch1]

def swapFragment (w : Width) (load : Bool) (caps : SwapCaps) : List SwapOp :=
  match w with
  | .w1 => []
  | .w2 => swap16 load caps
  | .w4 => swap32 load caps
  | .w8 => swap64 caps

def byte (v : Word) (i : Nat) : BitVec 8 := v.extractLsb' (8 * i) 8

-- The low architectural bytes in the opposite endian order.
def reverseBytes (w : Width) (v : Word) : Word :=
  match w with
  | .w1 => (byte v 0).zeroExtend 64
  | .w2 => ((byte v 0) ++ (byte v 1)).zeroExtend 64
  | .w4 => ((byte v 0) ++ (byte v 1) ++ (byte v 2) ++ (byte v 3)).zeroExtend 64
  | .w8 => (byte v 0) ++ (byte v 1) ++ (byte v 2) ++ (byte v 3) ++
           (byte v 4) ++ (byte v 5) ++ (byte v 6) ++ (byte v 7)

def write (s : Value → Word) (dst : Value) (data : Word) : Value → Word :=
  fun r => if r = dst then data else s r

def eval (s : Value → Word) : SwapOp → Value → Word
  | .mov dst lit => write s dst lit
  | .shl dst src shift => write s dst (s src <<< shift)
  | .shr dst src shift => write s dst (s src >>> shift)
  | .and dst left right => write s dst (s left &&& s right)
  | .andLiteral dst src mask => write s dst (s src &&& mask)
  | .or dst left right => write s dst (s left ||| s right)
  | .extract dst src off count => write s dst ((s src).extractLsb' off count |>.zeroExtend 64)
  | .bswap w dst src _ => write s dst (reverseBytes w (s src))

def swapValue (w : Width) (load : Bool) (caps : SwapCaps) (x : Word) : Word :=
  ((swapFragment w load caps).foldl eval
      (fun r => if r = .operand ∨ r = .result then x else 0)) .result

def low (w : Width) (x : Word) : Word :=
  match w with
  | .w1 => x &&& 255
  | .w2 => x &&& 65535
  | .w4 => x &&& 0xffffffff
  | .w8 => x

macro "reduceSwap" : tactic =>
  `(tactic| simp [swapValue, swapFragment, swap16, swap32, swap64, cExtend8, eval, write,
    reverseBytes, byte, low, List.foldl])

theorem unsignedLoadSwap (w : Width) (caps : SwapCaps) (x : Word) :
    swapValue w true caps (low w x) = reverseBytes w x := by
  rcases caps with ⟨native, extract⟩
  cases w <;> cases native <;> cases extract <;> reduceSwap <;> bv_decide

theorem narrowStoreSwap (w : Width) (caps : SwapCaps) (x : Word) :
    low w (swapValue w false caps x) = reverseBytes w x := by
  rcases caps with ⟨native, extract⟩
  cases w <;> cases native <;> cases extract <;> reduceSwap <;> bv_decide


structure Options where
  guestBig : Bool
  hostBig : Bool
  hostOrder : BitVec 8
  parallel : Bool
  mmu : BitVec 5
  memorySwap : Bool
  swap : SwapCaps
  plugin : Bool

inductive Op where
  | mb (typeTag : Nat) (mask : BitVec 8)
  | movAddressI64
  | qemuLdI64 (sizeFlag : BitVec 3) (descriptor : BitVec 32)
  | qemuStI64 (sizeFlag : BitVec 3) (descriptor : BitVec 32) (converted : Bool)
  | loadSwap (op : SwapOp)
  | storeSwap (op : SwapOp)
  | stPluginValueI64
  | pluginMemCb (typeTag : Nat) (savedAddress : Bool) (descriptor : BitVec 32)
  deriving DecidableEq

def sizeCode : Width → BitVec 3
  | .w1 => 0
  | .w2 => 1
  | .w4 => 2
  | .w8 => 3

def requestedEndian (w : Width) (o : Options) : Bool :=
  w != .w1 && o.guestBig != o.hostBig

def cCanonical (w : Width) (o : Options) : BitVec 32 :=
  let size := (sizeCode w).zeroExtend 32
  let memop := size ||| (if requestedEndian w o then 0x10 else 0)
  let alignment := if size = 0 then memop ||| 0xe0 else memop
  if o.parallel then alignment else (alignment &&& ~~~0xe00#32) ||| 0xa00

def memopIdx (descriptor : BitVec 32) (index : BitVec 5) : BitVec 32 :=
  (descriptor <<< 5#32) ||| index.zeroExtend 32

def reqMO (load : Bool) (o : Options) : List Op :=
  let desired : BitVec 8 := if load then 0x03 else 0x0c
  let needed := (desired &&& 0x0d) &&& ~~~o.hostOrder
  if needed = 0 then [] else [.mb 0 (needed ||| 0x30)]

def pluginMem (load : Bool) (o : Options) (original : BitVec 32) : List Op :=
  if o.plugin then
    let dir : BitVec 32 := if load then 1 else 2
    [.stPluginValueI64, .pluginMemCb 0 load (original ||| dir <<< 16#32)]
  else []

def qemuLd (w : Width) (o : Options) : List Op :=
  let c := cCanonical w o
  let fallback := c.getLsbD 4 && !o.memorySwap
  let actual := if fallback then c &&& ~~~0x10#32 else c
  reqMO true o ++ (if o.plugin then [.movAddressI64] else []) ++
    [.qemuLdI64 (sizeCode w) (memopIdx actual o.mmu)] ++
    (if fallback then (swapFragment w true o.swap).map .loadSwap else []) ++
    pluginMem true o (memopIdx c o.mmu)

def qemuSt (w : Width) (o : Options) : List Op :=
  let c := cCanonical w o
  let fallback := c.getLsbD 4 && !o.memorySwap
  let actual := if fallback then c &&& ~~~0x10#32 else c
  reqMO false o ++
    (if fallback then (swapFragment w false o.swap).map .storeSwap else []) ++
    [.qemuStI64 (sizeCode w) (memopIdx actual o.mmu) fallback] ++
    pluginMem false o (memopIdx c o.mmu)

def descriptor (w : Width) (swap parallel : Bool) : BitVec 32 :=
  let layout : BitVec 32 := match w with
    | .w1 => 0xe0
    | .w2 => 1
    | .w4 => 2
    | .w8 => 3
  (if parallel then 0 else 0xa00) ||| layout ||| (if swap then 0x10 else 0)

def scalarPlan (load : Bool) (w : Width) (o : Options) : List Op :=
  let swap := requestedEndian w o
  let software := swap && !o.memorySwap
  let oi := memopIdx (descriptor w (swap && o.memorySwap) o.parallel) o.mmu
  let original := memopIdx (descriptor w swap o.parallel) o.mmu
  let word := sizeCode w
  if load then
    reqMO true o ++ (if o.plugin then [.movAddressI64] else []) ++ [.qemuLdI64 word oi] ++
      (if software then (swapFragment w true o.swap).map .loadSwap else []) ++ pluginMem true o original
  else
    reqMO false o ++ (if software then (swapFragment w false o.swap).map .storeSwap else []) ++
      [.qemuStI64 word oi software] ++ pluginMem false o original

private theorem descriptors (w : Width) (o : Options) :
    let original := cCanonical w o
    let fallback := original.getLsbD 4 && !o.memorySwap
    original = descriptor w (requestedEndian w o) o.parallel ∧
    fallback = (requestedEndian w o && !o.memorySwap) ∧
    (if fallback then original &&& ~~~0x10#32 else original) =
      descriptor w (requestedEndian w o && o.memorySwap) o.parallel := by
  rcases o with ⟨guest, host, order, parallel, mmu, swapping, ops, plugin⟩
  cases w <;> cases guest <;> cases host <;> cases parallel <;> cases swapping <;>
    simp [cCanonical, descriptor, requestedEndian, sizeCode] <;> bv_decide

theorem genericPublication (w : Width) (o : Options) :
    qemuLd w o = scalarPlan true w o ∧ qemuSt w o = scalarPlan false w o := by
  obtain ⟨original, fallback, actual⟩ := descriptors w o
  simp only [qemuLd, qemuSt, scalarPlan]
  rw [actual, fallback, original]
  exact ⟨rfl, rfl⟩

end TcgMemory.ScalarPublication
