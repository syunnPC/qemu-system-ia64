# SPDX-License-Identifier: GPL-2.0-or-later
"""Normalize the register NaT sequences emitted by the ordinary A1–A5 path."""

from Integer import check as c


def validate(source, name, expected):
    c.require(c.compact(c.function(source, name)) == c.compact(expected),
              f"Unexpected A1–A5 NaT emitter {name}")


def validate_gr_primitives(source):
    validate(source, "ia64_nat_known", """
        uint64_t bit;
        if (reg == 0) { return IA64_NAT_CLEAR; }
        bit = UINT64_C(1) << (reg % 64);
        if (ctx->memory.nat_known_clear[reg / 64] & bit) { return IA64_NAT_CLEAR; }
        if (ctx->memory.nat_known_set[reg / 64] & bit) { return IA64_NAT_SET; }
        return IA64_NAT_UNKNOWN;
    """)
    validate(source, "ia64_insn_nat_known", """
        const DisasContext *ctx = insn ? insn->ctx : NULL;
        return ctx ? ia64_nat_known(ctx, reg) : IA64_NAT_UNKNOWN;
    """)
    validate(source, "ia64_gen_gr_nat_clear", """
        if (reg == 0) { return; }
        ia64_gen_note_stacked_gr_write(insn, reg);
        if (ia64_insn_nat_known(insn, reg) == IA64_NAT_CLEAR) { return; }
        tcg_gen_andi_i64(cpu_nat[reg / 64], cpu_nat[reg / 64], ~(1ULL << (reg % 64)));
    """)
    validate(source, "ia64_gen_gr_nat_set", """
        if (reg == 0) { return; }
        ia64_gen_note_stacked_gr_write(insn, reg);
        if (ia64_insn_nat_known(insn, reg) == IA64_NAT_SET) { return; }
        tcg_gen_ori_i64(cpu_nat[reg / 64], cpu_nat[reg / 64], 1ULL << (reg % 64));
    """)
    validate(source, "ia64_gen_gr_nat_read", """
        TCGv_i64 bit;
        if (reg == 0) { return tcg_constant_i64(0); }
        bit = tcg_temp_new_i64();
        tcg_gen_shri_i64(bit, cpu_nat[reg / 64], reg % 64);
        tcg_gen_andi_i64(bit, bit, 1);
        return bit;
    """)
    validate(source, "ia64_gen_gr_nat_assign", "ia64_gen_gr_nat_assign_masked(insn, reg, bit, 1);")
    validate(source, "ia64_gen_gr_nat_assign_masked", """
        IA64KnownNat old_known;
        TCGv_i64 cleared;
        TCGv_i64 set;
        uint64_t dst_mask;
        if (reg == 0) { return; }
        ia64_gen_note_stacked_gr_write(insn, reg);
        old_known = ia64_insn_nat_known(insn, reg);
        dst_mask = 1ULL << (reg % 64);
        if (old_known == IA64_NAT_CLEAR) { cleared = cpu_nat[reg / 64]; }
        else {
            cleared = tcg_temp_new_i64();
            tcg_gen_andi_i64(cleared, cpu_nat[reg / 64], ~dst_mask);
        }
        if (old_known == IA64_NAT_SET) { set = cpu_nat[reg / 64]; }
        else {
            set = tcg_temp_new_i64();
            tcg_gen_ori_i64(set, cpu_nat[reg / 64], dst_mask);
        }
        tcg_gen_movcond_i64(TCG_COND_TSTNE, cpu_nat[reg / 64], source,
                            tcg_constant_i64(source_mask), set, cleared);
    """)


def validate_gr_dispatch(source, integer):
    validate(source, "ia64_gen_gr_nat_from_1", """
        IA64KnownNat known;
        if (dst == 0) { return; }
        if (dst == src) {
            ia64_gen_note_stacked_gr_write(insn, dst);
            return;
        }
        known = ia64_insn_nat_known(insn, src);
        if (known == IA64_NAT_CLEAR) { ia64_gen_gr_nat_clear(insn, dst); }
        else if (known == IA64_NAT_SET) { ia64_gen_gr_nat_set(insn, dst); }
        else {
            ia64_gen_gr_nat_assign_masked(insn, dst, cpu_nat[src / 64], 1ULL << (src % 64));
        }
    """)
    validate(source, "ia64_gen_gr_nat_or_from_1", """
        IA64KnownNat src_known;
        TCGv_i64 set;
        uint64_t dst_mask;
        uint64_t src_mask;
        if (dst == 0) { return; }
        if (dst == src || ia64_insn_nat_known(insn, dst) == IA64_NAT_SET) {
            ia64_gen_note_stacked_gr_write(insn, dst);
            return;
        }
        src_known = ia64_insn_nat_known(insn, src);
        if (src_known == IA64_NAT_CLEAR) { ia64_gen_note_stacked_gr_write(insn, dst); return; }
        if (src_known == IA64_NAT_SET) { ia64_gen_gr_nat_set(insn, dst); return; }
        ia64_gen_note_stacked_gr_write(insn, dst);
        dst_mask = 1ULL << (dst % 64);
        src_mask = 1ULL << (src % 64);
        set = tcg_temp_new_i64();
        tcg_gen_ori_i64(set, cpu_nat[dst / 64], dst_mask);
        tcg_gen_movcond_i64(TCG_COND_TSTNE, cpu_nat[dst / 64], cpu_nat[src / 64],
                            tcg_constant_i64(src_mask), set, cpu_nat[dst / 64]);
    """)
    validate(source, "ia64_gen_gr_nat_from_2", """
        IA64KnownNat known1;
        IA64KnownNat known2;
        TCGv_i64 bit;
        TCGv_i64 src_bit;
        if (dst == 0) { return; }
        known1 = ia64_insn_nat_known(insn, src1);
        known2 = ia64_insn_nat_known(insn, src2);
        if (known1 == IA64_NAT_SET || known2 == IA64_NAT_SET) {
            ia64_gen_gr_nat_set(insn, dst);
            return;
        }
        if (known1 == IA64_NAT_CLEAR) { ia64_gen_gr_nat_from_1(insn, dst, src2); return; }
        if (known2 == IA64_NAT_CLEAR) { ia64_gen_gr_nat_from_1(insn, dst, src1); return; }
        if (src1 / 64 == src2 / 64) {
            ia64_gen_gr_nat_assign_masked(insn, dst, cpu_nat[src1 / 64],
                                        (1ULL << (src1 % 64)) | (1ULL << (src2 % 64)));
            return;
        }
        bit = ia64_gen_gr_nat_read(src1);
        src_bit = ia64_gen_gr_nat_read(src2);
        tcg_gen_or_i64(bit, bit, src_bit);
        ia64_gen_gr_nat_assign(insn, dst, bit);
    """)
    validate(integer, "ia64_gen_integer_nat_from_1", """
        if (dst == src) { ia64_gen_note_stacked_gr_write(insn, dst); return; }
        ia64_gen_gr_nat_from_1(insn, dst, src);
    """)
    validate(integer, "ia64_gen_integer_nat_from_2", """
        if (src1 == src2) { ia64_gen_integer_nat_from_1(insn, dst, src1); return; }
        if (dst == src1) { ia64_gen_gr_nat_or_from_1(insn, dst, src2); return; }
        if (dst == src2) { ia64_gen_gr_nat_or_from_1(insn, dst, src1); return; }
        ia64_gen_gr_nat_from_2(insn, dst, src1, src2);
    """)


def generate_nat_trace(root):
    target = root / "target/ia64/translate"
    translator = c.stripped((target / "translate.c").read_text(encoding="utf-8"))
    integer = c.stripped((target / "gen-integer.c").read_text(encoding="utf-8"))
    validate_gr_primitives(translator)
    validate_gr_dispatch(translator, integer)
    return """
namespace IA64Alu

def cPackedNaTFact (clear set : Nat → BitVec 64) (r : AluGR) : PackedNaTFact :=
  let offset := r.val % 64
  if r = 0 then .clear
  else if (clear (r.val / 64)).getLsbD offset then .clear
  else if (set (r.val / 64)).getLsbD offset then .set
  else .unknown

private def cDirty (dirty : DirtyFacts) (r : AluGR) : List PackedNaTOp :=
  (cDirtyOps r dirty).map .dirty

private def cPackedConstant (write : Bool) (old : PackedNaTFact) (r : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = 0 then [] else
    cDirty dirty r ++
      (if old = (if write then .set else .clear) then []
       else let dst := PackedNaTArg.word (r.val / 64)
            let mask := (1 : BitVec 64) <<< (r.val % 64)
            if write then [.ori dst dst mask] else [.andi dst dst (~~~mask)])

private def cPackedMasked (old : PackedNaTFact) (r : AluGR) (dirty : DirtyFacts)
    (test : PackedNaTArg) (mask : BitVec 64) (fresh : Nat) : List PackedNaTOp :=
  if r = 0 then [] else
    let dst := PackedNaTArg.word (r.val / 64)
    let dstMask := (1 : BitVec 64) <<< (r.val % 64)
    let (afterClear, cleared, next) :=
      if old = .clear then ([], dst, fresh)
      else ([PackedNaTOp.andi (.temp fresh) dst (~~~dstMask)], .temp fresh, fresh + 1)
    let (afterSet, set) :=
      if old = .set then ([], dst)
      else ([PackedNaTOp.ori (.temp next) dst dstMask], .temp next)
    (cDirty dirty r ++ afterClear) ++ afterSet ++ [.testSelect dst test mask set cleared]

private def cPackedRead (r : AluGR) (fresh : Nat) : List PackedNaTOp × PackedNaTArg :=
  if r = 0 then ([], .constant 0)
  else
    let dest := PackedNaTArg.temp fresh
    ([.shri dest (.word (r.val / 64)) (r.val % 64), .andi dest dest 1], dest)

private def cUnary (facts : AluGR → PackedNaTFact) (r s : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = 0 then []
  else if r = s then cDirty dirty r
  else if facts s = .clear then cPackedConstant false (facts r) r dirty
  else if facts s = .set then cPackedConstant true (facts r) r dirty
  else cPackedMasked (facts r) r dirty (.word (s.val / 64)) ((1 : BitVec 64) <<< (s.val % 64)) 0

private def cOrFromOne (facts : AluGR → PackedNaTFact) (r s : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = 0 then []
  else if r = s ∨ facts r = .set then cDirty dirty r
  else if facts s = .clear then cDirty dirty r
  else if facts s = .set then cPackedConstant true (facts r) r dirty
  else
    let set := PackedNaTArg.temp 0
    let dst := PackedNaTArg.word (r.val / 64)
    cDirty dirty r ++
      [.ori set dst ((1 : BitVec 64) <<< (r.val % 64)),
       .testSelect dst (.word (s.val / 64)) ((1 : BitVec 64) <<< (s.val % 64)) set dst]

private def cBinary (facts : AluGR → PackedNaTFact) (r s t : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = 0 then []
  else if facts s = .set ∨ facts t = .set then cPackedConstant true (facts r) r dirty
  else if facts s = .clear then cUnary facts r t dirty
  else if facts t = .clear then cUnary facts r s dirty
  else if s.val / 64 = t.val / 64 then
    cPackedMasked (facts r) r dirty (.word (s.val / 64))
      (((1 : BitVec 64) <<< (s.val % 64)) ||| ((1 : BitVec 64) <<< (t.val % 64))) 0
  else
    let (left, a) := cPackedRead s 0
    let (right, b) := cPackedRead t (if s = 0 then 0 else 1)
    let next := (if s = 0 then 0 else 1) + (if t = 0 then 0 else 1)
    left ++ right ++ [.or a a b] ++ cPackedMasked (facts r) r dirty a 1 next

private def cIntegerUnary (facts : AluGR → PackedNaTFact) (r s : AluGR) (dirty : DirtyFacts) :
    List PackedNaTOp :=
  if r = s then cDirty dirty r else cUnary facts r s dirty

def cOrdinaryPackedNaT (transfer : NatTransfer) (dst left right : AluGR)
    (clear set : Nat → BitVec 64) (dirty : DirtyFacts) : List PackedNaTOp :=
  let facts := cPackedNaTFact clear set
  let resolve := fun source => if source = NatSource.left then left else right
  if dst = 0 then []
  else match transfer with
  | .unary .base source => cUnary facts dst (resolve source) dirty
  | .unary .optimized source => cIntegerUnary facts dst (resolve source) dirty
  | .binary .base l r => cBinary facts dst (resolve l) (resolve r) dirty
  | .binary .optimized l r =>
    let s := resolve l
    let t := resolve r
    if s = t then cIntegerUnary facts dst s dirty
    else if dst = s then cOrFromOne facts dst t dirty
    else if dst = t then cOrFromOne facts dst s dirty
    else cBinary facts dst s t dirty

end IA64Alu
"""
