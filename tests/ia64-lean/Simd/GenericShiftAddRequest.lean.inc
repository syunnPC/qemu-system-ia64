
namespace IA64Simd.Emission.GenericRequest

open IA64GenericTail (Abi Ref Operand Operation)
open FullDecodeSpec (Form UnitCode Slot Observation BundleContract aRecord aBundle aBundleEncoding slotBits)
open FullDecodeImplementation

def cShiftAddHelper (host : IA64HelperEmitters.Host) (abi : Abi) (site count : Nat) (a b : Fin 128) :
    List Request :=
  let wrapper := IA64HelperEmitters.compiled_simd_pshladd2 host
  let refs := [Ref.simdResult site, cGrSrc a, cGrSrc b, .i32 (BitVec.ofNat 32 count)]
  let operand := fun arg : IA64HelperEmitters.Operand =>
    Operand.mk arg.conversion (refs[arg.parameter]?.getD .env)
  (IA64GenericTail.cAppendCall abi site (wrapper.result.map operand).toList
    (wrapper.inputs.map operand) wrapper.metadata).map .call

def shiftAddHelper (abi : Abi) (site count : Nat) (a b : Fin 128) : List Request :=
  (IA64GenericTail.appendCall abi site [⟨.i64, .simdResult site⟩]
    [⟨.i64, cGrSrc a⟩, ⟨.i64, cGrSrc b⟩, ⟨.i32, .i32 (BitVec.ofNat 32 count)⟩]
    ⟨"helper_info_simd_pshladd2", "helper_simd_pshladd2",
      "uint64_t (uint64_t, uint64_t, uint32_t)", "simd_pshladd2", 1316, 5⟩).map .call

theorem shiftAddHelperPublication (host : IA64HelperEmitters.Host) (abi : Abi)
    (site count : Nat) (a b : Fin 128) :
    cShiftAddHelper host abi site count a b = shiftAddHelper abi site count a b := by
  cases host <;> simp only [cShiftAddHelper, IA64GenericTail.callPublication] <;> rfl

def cBitSelect (caps : Choices) : List Request :=
  if caps.bitSelect then [.vectorIR ⟨.bitSelect, 0, .result, [.vector .mask, .vector .right, .vector .result]⟩]
  else
    .vectorIR (vectorPair .bitAnd 0 .bitTrue .mask .right) ::
      (if caps.bitAndc then [.vectorIR (vectorPair .bitAndc 0 .result .result .mask)]
       else
        (if caps.bitNot then [.vectorIR ⟨.bitNot, 0, .bitNot, [.vector .mask]⟩]
         else [.vectorIR ⟨.bitXor, 0, .bitNot, [.vector .mask, .allOnes]⟩]) ++
          [.vectorIR (vectorPair .bitAnd 0 .result .result .bitNot)]) ++
      [.vectorIR (vectorPair .bitOr 0 .result .result .bitTrue)]

def bitSelect (caps : Choices) : List Request :=
  let finish := Request.vectorIR ⟨.bitOr, 0, .result, [.vector .result, .vector .bitTrue]⟩
  let included := Request.vectorIR ⟨.bitAnd, 0, .bitTrue, [.vector .mask, .vector .right]⟩
  let excluded := Request.vectorIR ⟨.bitAndc, 0, .result, [.vector .result, .vector .mask]⟩
  let kept := Request.vectorIR ⟨.bitAnd, 0, .result, [.vector .result, .vector .bitNot]⟩
  match caps.bitSelect, caps.bitAndc, caps.bitNot with
  | true, _, _ => [.vectorIR ⟨.bitSelect, 0, .result, [.vector .mask, .vector .right, .vector .result]⟩]
  | false, true, _ => [included, excluded, finish]
  | false, false, true => [included, .vectorIR ⟨.bitNot, 0, .bitNot, [.vector .mask]⟩, kept, finish]
  | false, false, false =>
      [included, .vectorIR ⟨.bitXor, 0, .bitNot, [.vector .mask, .allOnes]⟩, kept, finish]

theorem bitSelectPublication (caps : Choices) : cBitSelect caps = bitSelect caps := by
  cases b : caps.bitSelect <;> cases a : caps.bitAndc <;> cases n : caps.bitNot <;>
    simp [cBitSelect, bitSelect, b, a, n, vectorPair]

def shiftAddLane (count : Nat) (a b : Scalar) : List Request :=
  .moveI64 .result (.literal 0) :: (List.range 4).flatMap fun i =>
    let out := Scalar.laneResult i
    [.extractI64 true (.laneA i) a (16 * i) 16, .extractI64 true (.laneB i) b (16 * i) 16,
     .shiftI64 .sar out (.laneA i) count, .binaryI64 .add out out (.laneB i),
     .binaryI64 .maxSigned out out (.literal (-32768)), .binaryI64 .minSigned out out (.literal 32767)] ++
    packLane 65535 (16 * i) out

def cShiftAddVector (left : Bool) (caps : Choices) (count : Nat) (a b : Scalar) : List Request :=
  let initial := [Request.duplicateV64 .left a, .duplicateV64 .right b]
  if left then
    initial ++ [.moveV64 .result .left] ++
      (List.range count).flatMap (fun _ => cIssue caps (vectorPair .ssadd 1 .result .result .result)) ++
      cIssue caps ⟨.sari, 1, .mask, [.vector .result, .immediate count]⟩ ++
      cIssue caps (vectorPair .cmpEq 1 .mask .mask .left) ++
      cIssue caps (vectorPair .ssadd 1 .right .result .right) ++ cBitSelect caps ++ vectorOutput caps .result
  else
    initial ++ cIssue caps ⟨.sari, 1, .left, [.vector .left, .immediate count]⟩ ++
      cIssue caps (vectorPair .ssadd 1 .left .left .right) ++ vectorOutput caps .left

def shiftAddVector (left : Bool) (caps : Choices) (count : Nat) (a b : Scalar) : List Request :=
  let initial := [Request.duplicateV64 .left a, .duplicateV64 .right b]
  let saturated := fun dst src1 src2 => issue (caps.operation .ssadd 1)
    ⟨.ssadd, 1, dst, [.vector src1, .vector src2]⟩
  let arithmetic := fun dst src => issue (caps.operation .sari 1) ⟨.sari, 1, dst, [.vector src, .immediate count]⟩
  match left with
  | true => initial ++ [.moveV64 .result .left] ++ (List.replicate count (saturated .result .result .result)).flatten ++
      arithmetic .mask .result ++ issue (caps.operation .cmpEq 1) ⟨.cmpEq, 1, .mask, [.vector .mask, .vector .left]⟩ ++
      saturated .right .result .right ++ bitSelect caps ++ vectorOutput caps .result
  | false => initial ++ arithmetic .left .left ++ saturated .left .left .right ++ vectorOutput caps .left

private theorem flatRepeat {A : Type} (n : Nat) (a : List A) :
    (List.range n).flatMap (fun _ => a) = (List.replicate n a).flatten := by
  induction n with
  | zero => rfl
  | succ n step =>
    rw [List.range_succ, List.flatMap_append, step, List.replicate_succ]
    have repeatRight : ∀ k, (List.replicate k a).flatten ++ a = a ++ (List.replicate k a).flatten := by
      intro k
      induction k with
      | zero => simp
      | succ k ih =>
        simp only [List.replicate_succ, List.flatten_cons, List.append_assoc]
        rw [ih]
    simpa only [List.flatMap_cons, List.flatMap_nil, List.append_nil, List.flatten_cons] using repeatRight n

theorem shiftAddVectorPublication (left : Bool) (caps : Choices) (count : Nat) (a b : Scalar) :
    cShiftAddVector left caps count a b = shiftAddVector left caps count a b := by
  cases left <;> simp [cShiftAddVector, shiftAddVector, issuePublication, vectorPair,
    bitSelectPublication, flatRepeat]

def enoughForShiftAdd (left : Bool) (caps : Choices) : Bool :=
  caps.duplication && caps.operation .sari 1 != .absent &&
    (if left then caps.operation .cmpEq 1 != .absent else true) && caps.operation .ssadd 1 != .absent

def cShiftAdd (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (left : Bool)
    (count : Nat) (caps : Choices) (dst r2 r3 : Fin 128) : List Request :=
  if dst.val = 0 then [] else
    (if enoughForShiftAdd left caps then cShiftAddVector left caps count (gr r2) (gr r3)
     else if left then cShiftAddHelper host abi site count r2 r3 else shiftAddLane count (gr r2) (gr r3)) ++
    [.moveI64 (.gr dst) .result, .natFromTwo dst r2 r3]

def shiftAdd (abi : Abi) (site : Nat) (left : Bool) (count : Nat) (caps : Choices)
    (dst r2 r3 : Fin 128) : List Request :=
  if dst.val = 0 then [] else
    (if enoughForShiftAdd left caps then shiftAddVector left caps count (gr r2) (gr r3)
     else if left then shiftAddHelper abi site count r2 r3 else shiftAddLane count (gr r2) (gr r3)) ++
    [.moveI64 (.gr dst) .result, .natFromTwo dst r2 r3]

theorem shiftAddPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (left : Bool) (count : Nat) (caps : Choices) (dst r2 r3 : Fin 128) :
    cShiftAdd host abi site left count caps dst r2 r3 = shiftAdd abi site left count caps dst r2 r3 := by
  simp [cShiftAdd, shiftAdd, shiftAddVectorPublication, shiftAddHelperPublication]

end IA64Simd.Emission.GenericRequest
