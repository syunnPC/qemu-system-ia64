/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Simd.Emission

set_option maxHeartbeats 2000000

open IA64Alu IA64Alu.ValueEffects FullDecodeSpec IA64Simd
open IA64GenericBookkeeping (GenericIR TcgValue)

private def dataArgument : TcgValue Label → Option ValueArgument
  | .gr r => some (.gr r)
  | .literal word => some (.constant word)
  | .simdResult site => some (.temporary (4 * site + 3))
  | .simdTemporary site i => some (.temporary (4 * site + i))
  | _ => none

private theorem dataArgumentGR (r : IA64Tcg.Reg) :
    dataArgument (.gr (Label := Label) r) = some (.gr r) := rfl

private theorem dataArgumentLiteral (word : Word) :
    dataArgument (.literal (Label := Label) word) = some (.constant word) := rfl

private theorem dataArgumentResult (site : Nat) :
    dataArgument (.simdResult (Label := Label) site) = some (.temporary (4 * site + 3)) := rfl

private theorem dataArgumentTemp (site i : Nat) :
    dataArgument (.simdTemporary (Label := Label) site i) = some (.temporary (4 * site + i)) := rfl

private def dataInstruction (op : GenericIR Label) : Option IrValueInsn :=
  let bind (opcode : IrValueOpcode) (args : List (TcgValue Label)) : Option IrValueInsn :=
    (args.mapM dataArgument).map fun operands => ⟨opcode, operands⟩
  let imm (n : Nat) : TcgValue Label := .literal (BitVec.ofNat 64 n)
  match op with
  | .movI64 d a => bind .mov [d, a]
  | .xorI64 d a b => bind .xor [d, a, b]
  | .andI64 d a b => bind .and [d, a, b]
  | .orI64 d a b => bind .or [d, a, b]
  | .addI64 d a b => bind .add [d, a, b]
  | .subI64 d a b => bind .sub [d, a, b]
  | .shlI64 d a n => bind .shl [d, a, imm n]
  | .shrI64 d a n => bind .shr [d, a, imm n]
  | .extractI64 d a start width => do
    let operands ← [d, a].mapM dataArgument
    return ⟨.extract, operands ++ [.immediate (BitVec.ofNat 64 start), .immediate (BitVec.ofNat 64 width)]⟩
  | _ => none

def executeScalarData (v : Values) (ops : List (GenericIR Label)) : Option Values :=
  (ops.mapM dataInstruction).bind (execute v)

private def dataGR (v : Values) (r : IA64Tcg.Reg) : Word := ValueEffects.read v (grInput r)

private theorem registerArgument (r : IA64Tcg.Reg) :
    dataArgument (registerValue (Label := Label) r) = some (grInput r) := by
  by_cases zero : r.val = 0
  · have eq : r = 0 := Fin.ext zero
    simp [registerValue, zero, dataArgument, grInput, eq]
  · have ne : r ≠ 0 := fun eq => zero (congrArg Fin.val eq)
    simp [registerValue, zero, dataArgument, grInput, ne]

private theorem readAfterTemp (v : Values) (r : IA64Tcg.Reg) (value : Word) (n : Nat) :
    ValueEffects.read (write value v (.temporary n)) (grInput r) = dataGR v r := by
  unfold dataGR grInput
  split <;> simp [ValueEffects.read, write]

private theorem readTempWrite (v : Values) (value : Word) (written requested : Nat) :
    ValueEffects.read (write value v (.temporary written)) (.temporary requested) =
      if requested = written then value else ValueEffects.read v (.temporary requested) := by
  simp [ValueEffects.read, write]

private theorem dataGRWriteTemp (v : Values) (r : IA64Tcg.Reg) (value : Word) (n : Nat) :
    dataGR (write value v (.temporary n)) r = dataGR v r := readAfterTemp v r value n

def scalarDataResult (v : Values) (dst : IA64Tcg.Reg)
    (ops : List (GenericIR Label)) : Option Word :=
  (executeScalarData v ops).map fun after => after (.gr dst)

theorem averageDataResult (Label : Type) (v : Values) (site : Nat) (halfword : Bool)
    (dst left right : IA64Tcg.Reg) (imm : Word) (nonzero : dst.val ≠ 0) :
    scalarDataResult v dst (average (Label := Label) site halfword dst left right imm) =
      some (mediaSdmValue (media (.average halfword)) (dataGR v left) (dataGR v right) imm) := by
  cases halfword <;> by_cases zero : imm = 0#64 <;>
    simp [scalarDataResult, executeScalarData, average, media, mediaSdmValue, repeatedLowBit,
      nonzero, zero, dataInstruction, registerArgument, dataArgumentGR, dataArgumentLiteral,
      dataArgumentResult, dataArgumentTemp, List.mapM_cons, List.mapM_nil, execute, operate,
      readAfterTemp, dataGRWriteTemp, readTempWrite, readConst, getWritten, Nat.add_left_cancel_iff]
  · simpa only [tcg_average_8, if_false] using average_8 (dataGR v left) (dataGR v right) 0
  · simpa only [tcg_averageRaz_8, if_true] using averageRaz_8 (dataGR v left) (dataGR v right) 0
  · simpa only [tcg_average_16, if_false] using average_16 (dataGR v left) (dataGR v right) 0
  · simpa only [tcg_averageRaz_16, if_true] using averageRaz_16 (dataGR v left) (dataGR v right) 0


end IA64Simd.Emission
