/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64FpPublication

open IA64GenericTail

private def sourceHandles (i : Operands) (recipe : Recipe) : List Ref :=
  .env :: recipe.args.map (fun selector => .i32 (cArg i selector))

def cCall (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat) (i : Operands)
    (op : Opcode) : List Operation :=
  let recipe := sourceRecipe op
  let wrapper := sourceWrapper host recipe.helper
  let handles := sourceHandles i recipe
  let resolve := fun p : IA64HelperEmitters.Operand =>
    Operand.mk p.conversion (handles[p.parameter]?.getD .env)
  cAppendCall abi site (wrapper.result.map resolve).toList (wrapper.inputs.map resolve) wrapper.metadata

def expectedCall (abi : Abi) (site : Nat) (i : Operands) (op : Opcode) : List Operation :=
  let recipe := referenceRecipe op
  let args : List Operand := ⟨.ptr, .env⟩ ::
    recipe.args.map (fun selector => ⟨.i32, .i32 (expectedArg i selector)⟩)
  appendCall abi site [] args (IA64HelperEmitters.expectedMetadata (callProtocol recipe.helper))

theorem call_matches (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (i : Operands) (op : Opcode) : cCall host abi site i op = expectedCall abi site i op := by
  have args : cArg i = expectedArg i := funext (arguments_match i)
  simp only [cCall, expectedCall, recipes_match, sourceHandles, args,
    wrapper_matches, callPublication]
  cases op <;> rfl

end IA64FpPublication
