
namespace IA64Simd.Emission.GenericRequest

-- These capabilities are queried before any target expansion. All of the
-- scalar branches below finish inside the generic TCG API.
structure ScalarChoices where
  extract : Nat → Nat → Bool
  sextract : Nat → Nat → Bool
  andImmediate : Word → Bool
  andc : Bool
  eqv : Bool
  not : Bool

inductive ScalarOpcode where
  | mov | add | sub | and | or | xor | andc | eqv | not | shl | shr | sar
  | extract | sextract | selectLt | selectGtu
  deriving DecidableEq

structure ScalarOperation where
  opcode : ScalarOpcode
  dst : Scalar
  inputs : List Scalar
  positions : List Nat := []
  deriving DecidableEq

inductive DataEmission where
  | scalar (op : ScalarOperation)
  | vectorIR (op : VectorCall)
  | expand (call : VectorCall)
  | duplicateV64 (dst : Vector) (src : Scalar)
  | moveV64 (dst src : Vector)
  | copyI32 (src : Scalar)
  | vectorToI64 (dst : Scalar) (src : Vector)
  | storeVectorScratch (src : Vector)
  | loadVectorScratch (dst : Scalar)
  | call (op : IA64GenericTail.Operation)
  deriving DecidableEq

def rawMove (dst src : Scalar) : List ScalarOperation :=
  if dst = src then [] else [⟨.mov, dst, [src], []⟩]

def rawShift (op : ScalarOpcode) (dst src : Scalar) (amount : Nat) : List ScalarOperation :=
  if amount = 0 then rawMove dst src
  else [⟨op, dst, [src, .literal (BitVec.ofNat 64 amount)], []⟩]

def rawExtract (sign : Bool) (dst src : Scalar) (ofs len : Nat) : ScalarOperation :=
  ⟨if sign then .sextract else .extract, dst, [src], [ofs, len]⟩

def rawLowMask (caps : ScalarChoices) (dst src : Scalar) (len : Nat) : List ScalarOperation :=
  if len = 0 then rawMove dst (.literal 0)
  else if len ≥ 64 then rawMove dst src
  else if caps.extract 0 len then [rawExtract false dst src 0 len]
  else [⟨.and, dst, [src, .literal (cLaneMask len)], []⟩]

def publishExtract (caps : ScalarChoices) (sign : Bool) (dst src : Scalar) (ofs len : Nat) :
    List ScalarOperation :=
  let msb := ofs + len
  let useDirect := if sign then caps.sextract else caps.extract
  let shift := if sign then ScalarOpcode.sar else .shr
  if msb = 64 then rawShift shift dst src (64 - len)
  else if useDirect ofs len then [rawExtract sign dst src ofs len]
  else if !sign && ofs = 0 then rawLowMask caps dst src len
  else if useDirect 0 msb then [rawExtract sign dst src 0 msb] ++ rawShift shift dst dst ofs
  else if sign && useDirect 0 len then rawShift .shr dst src ofs ++ [rawExtract true dst dst 0 len]
  else if !sign && caps.andImmediate (cLaneMask len) then rawShift .shr dst src ofs ++ rawLowMask caps dst dst len
  else rawShift .shl dst src (64 - len - ofs) ++ rawShift shift dst dst (64 - len)

def rawNot (caps : ScalarChoices) (dst src : Scalar) : ScalarOperation :=
  if caps.not then ⟨.not, dst, [src], []⟩ else ⟨.xor, dst, [src, .literal (-1)], []⟩

def rawAndc (caps : ScalarChoices) (dst a b : Scalar) : List ScalarOperation :=
  if caps.andc then [⟨.andc, dst, [a, b], []⟩]
  else [rawNot caps (.scratch 3) b, ⟨.and, dst, [a, .scratch 3], []⟩]

def rawEqv (caps : ScalarChoices) (dst a b : Scalar) : List ScalarOperation :=
  if caps.eqv then [⟨.eqv, dst, [a, b], []⟩] else [⟨.xor, dst, [a, b], []⟩, rawNot caps dst dst]

def publishWrap (caps : ScalarChoices) (width : LaneWidth) (subtract : Bool)
    (dst a b : Scalar) : List ScalarOperation :=
  let t1 := Scalar.scratch 0
  let t2 := Scalar.scratch 1
  let t3 := Scalar.scratch 2
  let high := Scalar.literal (highLaneBits width)
  let early := if subtract then [⟨ScalarOpcode.or, t1, [a, high], []⟩] else rawAndc caps t1 a high
  let equiv := if subtract then rawEqv caps t3 a b else [⟨ScalarOpcode.xor, t3, [a, b], []⟩]
  early ++ rawAndc caps t2 b high ++ equiv ++
    [⟨if subtract then .sub else .add, dst, [t1, t2], []⟩,
     ⟨.and, t3, [t3, high], []⟩, ⟨.xor, dst, [dst, t3], []⟩]

def scalarOpcode : ScalarBinary → ScalarOpcode
  | .add => .add
  | .sub => .sub
  | .minSigned | .maxSigned => .selectLt
  | .shl => .shl
  | .shr => .shr
  | .sar => .sar
  | .and => .and
  | .or => .or

def publishBinary (caps : ScalarChoices) (op : ScalarBinary) (dst a b : Scalar) : List ScalarOperation :=
  match op, b with
  | .and, .literal mask =>
    if mask = 0 then rawMove dst (.literal 0)
    else if mask = -1 then rawMove dst a
    else
      let len := IA64Alu.firstUnset mask
      if mask = cLaneMask len && caps.extract 0 len then [rawExtract false dst a 0 len]
      else [⟨.and, dst, [a, b], []⟩]
  | .minSigned, _ => [⟨.selectLt, dst, [a, b, a, b], []⟩]
  | .maxSigned, _ => [⟨.selectLt, dst, [a, b, b, a], []⟩]
  | _, _ => [⟨scalarOpcode op, dst, [a, b], []⟩]

def dataEmission (caps : ScalarChoices) : Request → List DataEmission
  | .moveI64 d a => (rawMove d a).map .scalar
  | .wrapI64 width subtract dst a b => (publishWrap caps width subtract dst a b).map .scalar
  | .extractI64 sign dst a ofs len => (publishExtract caps sign dst a ofs len).map .scalar
  | .binaryI64 op dst a b => (publishBinary caps op dst a b).map .scalar
  | .shiftI64 op dst a n => (rawShift (scalarOpcode op) dst a n).map .scalar
  | .movcondGtuI64 dst a b yes no => [.scalar ⟨.selectGtu, dst, [a, b, yes, no], []⟩]
  | .extrlI64I32 a => [.copyI32 a]
  | .duplicateV64 v a => [.duplicateV64 v a]
  | .moveV64 d a => [.moveV64 d a]
  | .vectorIR shape => [.vectorIR shape]
  | .expandV64 shape => [.expand shape]
  | .vectorToI64 d v => [.vectorToI64 d v]
  | .storeVectorScratch v => [.storeVectorScratch v]
  | .loadVectorScratch d => [.loadVectorScratch d]
  | .call op => [.call op]
  | .natFromOne .. | .natFromTwo .. => []

end IA64Simd.Emission.GenericRequest
