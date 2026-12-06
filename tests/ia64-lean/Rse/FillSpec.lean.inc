/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace RseSpec

structure FillState where
  sof : BitVec 8
  sor : BitVec 8
  rrb : BitVec 8
  bol : U32
  bsp : Word
  bspstore : Word
  dirty : Int
  dirtyNat : Int
  clean : Int
  cleanNat : Int
  invalid : Int
  cfle : Bool
  physical : U32 → RegisterCell
  stacked : U32 → RegisterCell
  spillAddress : Word
  spill : RnatBits
  load : Option (Word × RnatBits)

structure FillInput where
  rsc : Word
  -- Address-ordered bytes observed by successful ordinary-RAM reads.
  ram : Word → Word
  stableRead : Word → Prop
  uninterrupted : Prop
  noShadow : Prop

def fillAddress (s : FillState) : Word :=
  s.bsp - BitVec.ofInt 64 (8 * (s.clean + s.cleanNat))

def fillPhysical (s : FillState) : U32 :=
  BitVec.ofInt 32 (wrapPhys (s.bol.toNat - s.clean))

def fillStore (file : U32 → RegisterCell) (index : U32) (word : RegisterCell) :
    U32 → RegisterCell :=
  fun r => if r = index then word else file r

def backingCollection (i : FillInput) (addr : Word) : RnatBits :=
  ⟨((spillRamWord (i.ram addr) (i.rsc.getLsbD 4)).extractLsb' 0 63).zeroExtend 64,
    (~~~(0 : BitVec 63)).zeroExtend 64⟩

-- SDM Vol. 2 sections 6.4, 6.5.2 and 6.8. A committed br.ret or rfi
-- with one missing dirty register and no missing RNAT word fills from the
-- oldest clean boundary. This case takes its NaT from a completed RAM group.
def fillReady (i : FillInput) (s : FillState) : Prop :=
  let addr := fillAddress s
  let c := collectWord addr
  s.dirty = -1 ∧ s.dirtyNat = 0 ∧
  0 ≤ s.clean ∧ s.clean ≤ 96 ∧ 0 ≤ s.cleanNat ∧ s.cleanNat ≤ 2 ∧
  0 < s.invalid ∧ s.invalid ≤ 96 ∧
  s.bol < 96 ∧ (s.rrb.zeroExtend 32 < rotateCount s.sof s.sor ∨
    rotateCount s.sof s.sor = 0) ∧
  addr.extractLsb' 0 3 = 0 ∧ collectBit addr ≠ 63 ∧
  s.load = some (c, backingCollection i c) ∧ s.spillAddress ≠ c ∧
  s.spillAddress ≠ collectWord (s.bspstore - 8) ∧
  i.stableRead addr ∧ i.stableRead c ∧ i.uninterrupted ∧ i.noShadow

def fillFromBackingStore (i : FillInput) (s : FillState) : FillState :=
  let addr := fillAddress s
  let c := collectWord addr
  let bigEndian := i.rsc.getLsbD 4
  let collection := backingCollection i c
  let p := fillPhysical s
  let v := physToVirt s.sof s.sor s.rrb s.bol p
  let loaded := (spillRamWord (i.ram addr) bigEndian,
    (collection.value >>> (collectBit addr).zeroExtend 64).getLsbD 0)
  { s with
    dirty := 0
    invalid := s.invalid - 1
    bspstore := s.bspstore - 8
    cfle := false
    physical := fillStore s.physical p loaded
    stacked := if v < s.sof.zeroExtend 32 then fillStore s.stacked v loaded else s.stacked
    load := some (c, collection) }

-- The RNAT doubleword immediately above BSP is visited before the last
-- stacked register. Both words remain stable for the uninterrupted fill.
def fillCrossingReady (i : FillInput) (s : FillState) : Prop :=
  s.dirty = -1 ∧ s.dirtyNat = -1 ∧ s.clean = 0 ∧ s.cleanNat = 0 ∧
  0 < s.invalid ∧ s.invalid ≤ 96 ∧
  s.bol < 96 ∧ (s.rrb.zeroExtend 32 < rotateCount s.sof s.sor ∨
    rotateCount s.sof s.sor = 0) ∧
  s.bsp.extractLsb' 0 3 = 0 ∧ collectBit s.bsp = 62 ∧
  s.bspstore = s.bsp + 16 ∧ s.load = none ∧
  s.spillAddress ≠ collectWord s.bsp ∧
  i.stableRead s.bsp ∧ i.stableRead (s.bsp + 8) ∧ i.uninterrupted ∧ i.noShadow

def fillCollectionFirst (i : FillInput) (s : FillState) : FillState :=
  { s with
    dirtyNat := 0
    bspstore := s.bsp + 8
    cfle := true
    load := some (s.bsp + 8, backingCollection i (s.bsp + 8)) }

def fillAcrossCollection (i : FillInput) (s : FillState) : FillState :=
  fillFromBackingStore i (fillCollectionFirst i s)

end RseSpec
