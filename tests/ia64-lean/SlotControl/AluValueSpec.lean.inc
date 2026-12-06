/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

-- Operand order includes the output operand. Temporaries are numbered
-- by allocation order within the instruction, including inlined ADDP4.
inductive ValueCond where
  | eq | ne | tstne | gtu | geu
  deriving DecidableEq

inductive ValueOp where
  | add | addi | sub | subi | and | andi | or | ori | xor | xori | not | shli | shri | movi | ext32u
  | select (cond : ValueCond)
  | depositBit
  deriving DecidableEq

inductive ValueOperand where
  | dst | left | right | pred | imm | constImm | constZero | literal (word : Nat) | temp (number : Nat)
  deriving DecidableEq

structure ValueInsn where
  opcode : ValueOp
  operands : List ValueOperand
  deriving DecidableEq

private def step (op : ValueOp) (destArg : ValueOperand) (args : List ValueOperand) : ValueInsn :=
  ⟨op, destArg :: args⟩

private def addp4Ops (first : Nat) (addend base : ValueOperand) : List ValueInsn :=
  let low := ValueOperand.temp first
  let high := ValueOperand.temp (first + 1)
  [step .add low [addend, base], step .ext32u low [low],
   step .shri high [base, .literal 30], step .andi high [high, .literal 3],
   step .shli high [high, .literal 61], step .or .dst [low, high]]

private def immediateLeft (op : ValueOp) : List ValueInsn :=
  [step .movi (.temp 0) [.imm], step op .dst [.temp 0, .right]]

-- Exact generic TCG value schedules, before the separate NaT write and
-- predication/completion control. SDM Vol. 3, §2 and formats A1–A5.
def ordinaryValueSpec : Opcode → List ValueInsn
  | .ADD => [step .add .dst [.left, .right]]
  | .ADD_ONE => [step .add (.temp 0) [.left, .right], step .addi .dst [.temp 0, .literal 1]]
  | .SUB_ONE => [step .sub (.temp 0) [.left, .right], step .subi .dst [.temp 0, .literal 1]]
  | .SUB => [step .sub .dst [.left, .right]]
  | .ADDP4 => addp4Ops 0 .left .right
  | .AND => [step .and .dst [.left, .right]]
  | .ANDCM => [step .not (.temp 0) [.right], step .and .dst [.left, .temp 0]]
  | .OR => [step .or .dst [.left, .right]]
  | .XOR => [step .xor .dst [.left, .right]]
  | .SHLADD => [step .shli (.temp 0) [.left, .imm], step .add .dst [.temp 0, .right]]
  | .SHLADDP4 => step .shli (.temp 0) [.left, .imm] :: addp4Ops 1 (.temp 0) .right
  | .SUB_IMM => immediateLeft .sub
  | .AND_IMM => immediateLeft .and
  | .ANDCM_IMM => [step .movi (.temp 0) [.imm], step .not (.temp 1) [.right],
                    step .and .dst [.temp 0, .temp 1]]
  | .OR_IMM => immediateLeft .or
  | .XOR_IMM => immediateLeft .xor
  | .ADDS | .ADDL => [step .addi .dst [.right, .imm]]
  | .ADDP4_IMM => addp4Ops 0 .constImm .right

private def predicatedValue (op : ValueOp) (args : List ValueOperand) : Option (List ValueInsn) :=
  some [step op (.temp 0) args, step (.select .ne) .dst [.pred, .constZero, .temp 0, .dst]]

def fastValueSpec : Opcode → Option (List ValueInsn)
  | .ADD => predicatedValue .add [.left, .right]
  | .SUB => predicatedValue .sub [.left, .right]
  | .AND => predicatedValue .and [.left, .right]
  | .OR => predicatedValue .or [.left, .right]
  | .XOR => predicatedValue .xor [.left, .right]
  | .ADDS | .ADDL => predicatedValue .addi [.right, .imm]
  | .AND_IMM => predicatedValue .andi [.right, .imm]
  | .OR_IMM => predicatedValue .ori [.right, .imm]
  | .XOR_IMM => predicatedValue .xori [.right, .imm]
  | _ => none

inductive FrameCond where
  | gtu | geu
  deriving DecidableEq

inductive FrameOp where
  | loadCfmSof
  | branchSof (cond : FrameCond) (bound : BitVec 32)
  | moveIp (faultIp : BitVec 64)
  | raiseException (number : BitVec 32) (ip raw : BitVec 64) (slot : BitVec 32)
  | validLabel
  deriving DecidableEq

-- The destination-zero arm has no valid edge. An unchecked stacked
-- destination branches around the nonreturning request on SOF > dst-32.
def frameOpsSpec (dst : IA64Tcg.Reg) (checked : Nat) (cached : Bool)
    (ip raw : BitVec 64) (slot : BitVec 32) : List FrameOp :=
  let failure := [.moveIp ip, .raiseException 2 ip raw slot]
  if dst = 0 then failure
  else if dst.val < 32 ∨ dst.val < 32 + checked then []
  else
    (if cached then [] else [.loadCfmSof]) ++
      [.branchSof .gtu (BitVec.ofNat 32 (dst.val - 32))] ++ failure ++ [.validLabel]

inductive PredicateGate where
  | nullified
  | direct
  -- Skip the body on the condition comparing the named PR with zero;
  -- the skip label follows the body and precedes slot completion.
  | skipWhen (cond : ValueCond) (qp : IA64Tcg.Predicate)
  deriving DecidableEq

def predicateGateSpec (qp : IA64Tcg.Predicate) (known : Option Bool) : PredicateGate :=
  match known with
  | some true => .direct
  | some false => .nullified
  | none => if qp = 0 then .direct else .skipWhen .eq qp

inductive DebugOp where
  | maskPsr (mask : BitVec 64)
  | branchMasked (cond : ValueCond)
  | instructionDebug (ip : BitVec 64) (slot : BitVec 32)
  | continuation
  deriving DecidableEq

def debugOpsSpec (dynamic enabled : Bool) (ip : BitVec 64) (slot : BitVec 32) :
    List DebugOp :=
  let call := DebugOp.instructionDebug ip slot
  match dynamic, enabled with
  | false, false => []
  | false, true => [call]
  | true, _ => [.maskPsr (1 <<< (24 : Nat)), .branchMasked .eq, call, .continuation]

end IA64Alu
