/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu.BitCountEffects
open FullDecodeSpec FullDecodeImplementation ValueEffects
open IA64GenericTail (Abi ExitOptions)
open I29Effects (Outcome executeChosen selectedIssue valuesOnly slotBefore slotAfter)
open BooleanEffects (input boundGr)

inductive Kind where
  | population | leadingZeros

def format : Kind → FullDecodeSpec.Form
  | .population => populationFormat
  | .leadingZeros => leadingZeroFormat

def fields : Kind → Slot → Word → BitVec 2 → IA64Tcg.Slot
  | .population => populationFields
  | .leadingZeros => leadingZeroFields

-- Vol. 3 POPCNT explicitly sums the 64 bits; CLZ scans from the
-- sign bit until one or until all 64 positions have been scanned.
def result (kind : Kind) (i : IA64Tcg.Slot) (v : Values) : Word :=
  match kind with
  | .population => populationCount (input v i.r3)
  | .leadingZeros => leadingZeroCount (input v i.r3)

def copyNaT (i : IA64Tcg.Slot) (v : Values) : Bool := natBit v i.r3

def values (kind : Kind) (cap : Bool) (d : IA64Tcg.Slot) : List IrValueInsn :=
  match kind with
  | .population => populationValueSpec cap (.gr d.dst) (grInput d.r3)
  | .leadingZeros => leadingZeroValueSpec cap (.gr d.dst) (grInput d.r3)

private theorem counted (kind : Kind) (cap : Bool) (d : IA64Tcg.Slot) (v : Values) :
    execute v (values kind cap d) = some (write (result kind d v) v (.gr d.dst)) := by
  cases kind <;> cases cap
  all_goals
    simp only [values, populationValueSpec, leadingZeroValueSpec, if_true, Bool.false_eq_true,
      if_false, execute, operate, Option.bind, readConst, boundGr, result]
    try (split <;> simp_all [leadingZeroCount_zero])

def bodySpec : Kind → Bool → IA64Tcg.Slot → AluSlotOptions → List IrValueInsn
  | .population => populationBodySpec
  | .leadingZeros => leadingZeroBodySpec

private theorem copyCount (kind : Kind) (cap : Bool) (o : AluSlotOptions) (d : IA64Tcg.Slot)
    (v : Values) (live : d.dst ≠ 0) (sound : soundFacts o.masksClear o.masksSet v) :
    ∃ next, execute v (bodySpec kind cap d o) = some next ∧
      visible next =
        (fun r => if r = d.dst then result kind d v else v (.gr r),
         fun r => if r = d.dst then copyNaT d v else natBit v r) := by
  let staged := write (result kind d v) v (.gr d.dst)
  have done := counted kind cap d v
  have nats (r : AluGR) : natBit staged r = natBit v r :=
    natStorageNotGR r _ v _
  have cached : soundFacts o.masksClear o.masksSet staged := by
    intro r
    exact (nats r).symm ▸ sound r
  obtain ⟨next, after, observed⟩ := unaryNaTCopy o.valueCaps o.masksDirty d.dst d.r3 d.r2
    staged o.masksClear o.masksSet live cached
  refine ⟨next, ?_, ?_⟩
  · have shape : bodySpec kind cap d o = values kind cap d ++
        emitPacked o.valueCaps (ordinaryPackedNaTSpec (.unary .optimized .right)
          d.dst d.r2 d.r3 o.masksClear o.masksSet o.masksDirty) := by
      cases kind <;> simp [bodySpec, values, populationBodySpec, leadingZeroBodySpec, live, emitPacked]
    rw [shape, sequence, done]
    exact after
  · simp [observed, sdCopy, copyNaT, nats, staged, write]

end IA64Alu.BitCountEffects

namespace IA64Alu.BitCountEffects
open FullDecodeSpec FullDecodeImplementation ValueEffects
open IA64GenericTail (Abi ExitOptions)
open I29Effects (Outcome executeChosen selectedIssue valuesOnly slotBefore slotAfter)

def cSlot : Kind → IA64Slot.State → AluSlotOptions → Word → Bool →
    Word → Word → Word → BitVec 2 → Option (List AluSlotOp)
  | .population, s, o, _, cap => cPopulationSlot s o cap
  | .leadingZeros, s, o, cpuid, cap => cLeadingZeroSlot s o cpuid cap

def available : Kind → Word → Bool
  | .population, _ => true
  | .leadingZeros, cpuid => cpuid.getLsbD 32

def helperWrapper : Kind → IA64HelperEmitters.Host → IA64HelperEmitters.Wrapper
  | .population => cPopulationWrapper
  | .leadingZeros => cLeadingZeroWrapper

def helperDecl : Kind → IA64HelperEmitters.Declaration
  | .population => populationHelper
  | .leadingZeros => leadingZeroHelper

def spec (kind : Kind) (s : IA64Slot.State) (o : AluSlotOptions) (cpuid : Word) (cap : Bool)
    (d : IA64Tcg.Slot) : List AluSlotOp :=
  if available kind cpuid then slotSpec s o d (bodySpec kind cap d o) none
  else unavailableFeatureSpec s o d

private theorem observePublication (kind : Kind) (s : IA64Slot.State) (o : AluSlotOptions)
    (low high ip : Word) (index : BitVec 2) (cpuid : Word) (cap : Bool)
    (host : IA64HelperEmitters.Host) (abi : Abi) (exit : ExitOptions) (site : Nat)
    (legal : aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (format kind) low high index) :
    let d := fields kind (slotBits low high index) ip index
    let actual := (cSlot kind s o cpuid cap low high ip index).bind
      (publishSlot (sourceTail host abi) o exit site)
    actual = publishSlot (expectedTail abi) o exit site (spec kind s o cpuid cap d) ∧
      actual.isSome = true ∧ helperWrapper kind host = IA64HelperEmitters.expected (helperDecl kind) := by
  cases kind
  case population =>
    have r := publish_POPCNT s o low high ip index cap host abi exit site
    exact ⟨(r.1.1 legal).1, (r.1.1 legal).2, r.2⟩
  case leadingZeros =>
    have r := publish_CLZ s o low high ip index cpuid cap host abi exit site
    have shape : leadingZeroSlotSpec s o cpuid cap (slotBits low high index) ip index =
      spec .leadingZeros s o cpuid cap (leadingZeroFields (slotBits low high index) ip index) := by
      cases which : cpuid.getLsbD 32 <;>
        simp [leadingZeroSlotSpec, integerUnsupported, spec, available, ← BitVec.getLsbD_eq_getElem, which, bodySpec]
    exact ⟨(r.1.1 legal).1.trans (congrArg (publishSlot (expectedTail abi) o exit site) shape),
      (r.1.1 legal).2, r.2⟩

end IA64Alu.BitCountEffects

namespace IA64Alu.BitCountEffects
open FullDecodeSpec FullDecodeImplementation ValueEffects
open IA64GenericTail (Abi ExitOptions)
open I29Effects (Outcome executeChosen selectedIssue valuesOnly slotBefore slotAfter)

-- The absent CZ route checks qualification before publishing the
-- synchronous Illegal Operation request. The family statement keeps
-- its fault, nullified and runtime-qualification streams explicit.
private def exampleHigh (kind : Kind) : Word :=
  let cell : Word := match kind with
    | .population => 2
    | .leadingZeros => 3
  (7#64 <<< 19#64) ||| (1#64 <<< 16#64) ||| (1#64 <<< 15#64) ||| (1#64 <<< 10#64) ||| (cell <<< 12#64)

def Family (kind : Kind) : Prop :=
  (aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind)
    (1#64 <<< 52#64) (exampleHigh kind) 1) ∧
  ∀ (state : IA64Slot.State) (host : IA64HelperEmitters.Host) (abi : Abi) (leave : ExitOptions)
    (site : Nat) (o : AluSlotOptions) (v : Values) (sof : BitVec 8)
    (low high ip : Word) (index : BitVec 2) (cpuid : Word) (cap : Bool),
    let d := fields kind (slotBits low high index) ip index
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let pub := publishSlot (expectedTail abi) opt leave site
    let actual := (cSlot kind state opt cpuid cap low high ip index).bind
      (publishSlot (sourceTail host abi) opt leave site)
    aBundleEncoding reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit (format kind) low high index →
    predicateSound d.qp o.facts.predicate (ScalarEffects.qualifier v d) →
    o.facts.checkedSof ≤ sof.toNat →
    soundFacts o.masksClear o.masksSet v →
    actual = pub (spec kind state opt cpuid cap d) ∧
    actual.isSome = true ∧
    helperWrapper kind host = IA64HelperEmitters.expected (helperDecl kind) ∧
    (if available kind cpuid then
      ∃ pre body post : List PublishedAluOp,
        actual = some (pre ++ body ++ post) ∧
        pub (slotBefore d opt) = some pre ∧
        pub (normalIssueSpec opt d (bodySpec kind cap d opt)) = some body ∧
        pub (slotAfter state d opt) = some post ∧
        executeChosen v (selectedIssue d opt (ScalarEffects.qualifier v d) sof) (valuesOnly body) =
          some (NormalScalarEffects.reference (result kind) copyNaT d v sof)
     else
       let halted := featureFault d 2
       let leaving := featureCompletion state opt d
       let branch := match predicateGateSpec d.qp opt.facts.predicate with
         | .direct => halted
         | .nullified => leaving
         | .skipWhen cond qp => [.predicateBranch cond qp] ++ halted ++ [.afterPredicate] ++ leaving
       actual = pub (slotBefore d opt ++ branch) ∧
       taken (ScalarEffects.qualifier v d) (predicateGateSpec d.qp opt.facts.predicate) =
         ScalarEffects.qualifier v d)

theorem counts (kind : Kind) : Family kind := by
  constructor
  · cases kind <;> simp [aBundleEncoding, format, populationFormat, leadingZeroFormat,
      formUnit, aEncoding, iMajorSeven, iSevenFields, iCell, slotBits, templateBits,
      validTemplate, templateUnit, exampleHigh]
  · intro state host abi leave site o v sof low high ip index cpuid cap
    dsimp only
    intro legal facts frameCache nats
    let opt := {o with nextGroup := IA64Add.templateAddStop (templateBits low) index}
    let d := fields kind (slotBits low high index) ip index
    have source := observePublication kind state opt low high ip index cpuid cap host abi leave site legal
    refine ⟨source.1, source.2.1, source.2.2, ?_⟩
    cases supported : available kind cpuid
    case true =>
      have schedule : spec kind state opt cpuid cap d = slotSpec state opt d (bodySpec kind cap d opt) none :=
        if_pos supported
      have published := source.1.trans (congrArg (publishSlot (expectedTail abi) opt leave site) schedule)
      simpa only [supported, if_true] using NormalScalarEffects.normalSlotEffect state opt d v sof
        (result kind) copyNaT (bodySpec kind cap d opt) (fun live => copyCount kind cap opt d v live nats)
        facts frameCache abi leave site _ published source.2.1
    case false =>
      simp only [supported, Bool.false_eq_true, if_false]
      refine ⟨?_, predicateMatches _ _ _ facts⟩
      have rejected : spec kind state opt cpuid cap d = unavailableFeatureSpec state opt d :=
        if_neg (by rw [supported]; decide)
      rw [source.1, rejected]
      change publishSlot (expectedTail abi) opt leave site (unavailableFeatureSpec state opt d) =
        publishSlot (expectedTail abi) opt leave site (slotBefore d opt ++
          (match predicateGateSpec d.qp opt.facts.predicate with
            | .direct => featureFault d 2
            | .nullified => featureCompletion state opt d
            | .skipWhen cond qp => [.predicateBranch cond qp] ++ featureFault d 2 ++
              [.afterPredicate] ++ featureCompletion state opt d))
      cases gate : predicateGateSpec d.qp opt.facts.predicate <;>
        simp [unavailableFeatureSpec, featurePrelude, slotBefore, gate, List.append_assoc]

theorem popcntFamily : Family .population := counts .population
theorem clzFamily : Family .leadingZeros := counts .leadingZeros

end IA64Alu.BitCountEffects
