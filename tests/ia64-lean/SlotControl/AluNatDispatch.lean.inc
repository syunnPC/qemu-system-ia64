/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

inductive NatSource where
  | left
  | right
  deriving DecidableEq

inductive NatEmitter where
  | optimized
  | base
  deriving DecidableEq

inductive NatTransfer where
  | unary (emitter : NatEmitter) (source : NatSource)
  | binary (emitter : NatEmitter) (first second : NatSource)
  deriving DecidableEq

-- An A1–A5 immediate contributes no NaT. ADDP4's separate dispatch arms
-- use the basic GR helper, while the shared scalar arm visits the alias-aware helpers.
def ordinaryNatSpec : Opcode → NatTransfer
  | .ADDP4 => .binary .base .left .right
  | .ADDP4_IMM => .unary .base .right
  | .ADDS | .ADDL | .AND_IMM | .ANDCM_IMM | .OR_IMM | .XOR_IMM | .SUB_IMM =>
    .unary .optimized .right
  | _ => .binary .optimized .left .right

end IA64Alu
