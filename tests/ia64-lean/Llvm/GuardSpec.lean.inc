/- SPDX-License-Identifier: GPL-2.0-or-later -/

-- The region JIT's opcode-selection policy on the decoded instruction.
-- Operand names refer to the decoder's canonical operand slots.
def guardEntry (input : GuardInput) : Bool :=
  input.valid == 1 && input.qp == 0 && input.acquire == 0 && input.release == 0

def requireNop (input : GuardInput) : Bool :=
  input.encoding == code_DEFINED || input.encoding == code_IGNORED

def requireDestination (input : GuardInput) : Bool :=
  input.encoding == code_DEFINED && input.r1 != 0

def requireCompare (input : GuardInput) : Bool :=
  input.encoding == code_DEFINED && input.predUpdate == code_NORMAL && input.p1 != input.p2

def requireLoad (input : GuardInput) : Bool :=
  input.encoding == code_DEFINED && input.r1 != 0 &&
    (input.immUpdate == 0 && input.regUpdate == 0 || input.r3 != 0 && input.r3 != input.r1)

def requireStore (input : GuardInput) : Bool :=
  input.encoding == code_DEFINED && input.regUpdate == 0 && (input.immUpdate == 0 || input.r3 != 0)
