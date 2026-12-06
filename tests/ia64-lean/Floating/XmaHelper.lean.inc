/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64XmaPublication

open IA64HelperEmitters (Host Metadata Wrapper TempKind)

private def highProductLabel (signed : Bool) := if signed then "mulsh_i64" else "muluh_i64"

private def expectedHighMetadata (signed : Bool) : Metadata :=
  let label := highProductLabel signed
  let ty := if signed then "int64_t" else "uint64_t"
  let kind := if signed then 5 else 4
  ⟨"helper_info_" ++ label, "helper_" ++ label, ty ++ " (" ++ ty ++ ", " ++ ty ++ ")",
    label, kind + 8 * kind + 64 * kind, 5⟩

private def cHighWrapper (host : Host) (signed : Bool) : Wrapper :=
  if signed then compiled_mulsh_i64 host else compiled_muluh_i64 host

private def expectedHighWrapper (signed : Bool) : Wrapper :=
  let meta := expectedHighMetadata signed
  ⟨2, meta.record, meta.record, [.i64, .i64, .i64], some ⟨0, .i64⟩, [⟨1, .i64⟩, ⟨2, .i64⟩], meta⟩

theorem highMulWrapper_matches (host : Host) (signed : Bool) :
    cHighWrapper host signed = expectedHighWrapper signed := by
  cases host <;> cases signed <;> decide

structure Call where
  output : List (TempKind × Ref)
  parameters : List (TempKind × Ref)
  metadata : Metadata
  deriving DecidableEq

def cHighCall (host : Host) (signed : Bool) (dst a b : Ref) : Call :=
  let wrapper := cHighWrapper host signed
  let handles := [dst, a, b]
  let resolve := fun operand : IA64HelperEmitters.Operand =>
    (operand.conversion, handles[operand.parameter]?.getD (.literal 0))
  ⟨(wrapper.result.map resolve).toList, wrapper.inputs.map resolve, wrapper.metadata⟩

def expectedHighCall (signed : Bool) (dst a b : Ref) : Call :=
  ⟨[(.i64, dst)], [(.i64, a), (.i64, b)], expectedHighMetadata signed⟩

theorem highCall_matches (host : Host) (signed : Bool) (dst a b : Ref) :
    cHighCall host signed dst a b = expectedHighCall signed dst a b := by
  simp only [cHighCall, highMulWrapper_matches, expectedHighWrapper]
  rfl

private def highArgument : Ref → IA64GenericTail.Ref
  | .fr r => .extended 0 r.toNat
  | .scratch n => .extended 1 n
  | .literal v => .i64 v

private def highOperand (arg : TempKind × Ref) : IA64GenericTail.Operand :=
  ⟨arg.1, highArgument arg.2⟩

def cPublishHigh (host : Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (signed : Bool) (dst a b : Ref) : List IA64GenericTail.Operation :=
  let call := cHighCall host signed dst a b
  IA64GenericTail.cAppendCall abi site (call.output.map highOperand)
    (call.parameters.map highOperand) call.metadata

def expectedPublishHigh (signed : Bool) (dst a b : Ref) : List IA64GenericTail.Operation :=
  let call := expectedHighCall signed dst a b
  [.call (call.output.map highOperand) (call.parameters.map highOperand) call.metadata]

theorem highPublication (host : Host) (abi : IA64GenericTail.Abi) (site : Nat)
    (signed : Bool) (dst a b : Ref) :
    cPublishHigh host abi site signed dst a b = expectedPublishHigh signed dst a b := by
  simp [cPublishHigh, expectedPublishHigh, highCall_matches, IA64GenericTail.callPublication,
    expectedHighCall, highOperand, IA64GenericTail.appendCall,
    IA64GenericTail.needsExtension, IA64GenericTail.usesI32]

end IA64XmaPublication
