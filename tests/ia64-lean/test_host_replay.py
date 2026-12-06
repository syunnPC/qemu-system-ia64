# SPDX-License-Identifier: GPL-2.0-or-later
"""Bound the narrow release trace check to the captured instruction and arms."""

import unittest

from HostLitmus.replay import require_fused_release, require_narrow_release


def marker(ip):
    return f" ---- {ip:016x} 0000000000000000 0000000000000000\n"


NARROW = """mb rel:rw+ww
brcond_i64 loc31,$0xffffffff,gtu,$L7
extrl_i64_i32 tmp37,loc31
extrl_i64_i32 tmp38,loc30
call atomic_cmpxchgl_le,$0x2,$1,tmp39,env,loc29,tmp37,tmp38,$0x40
extu_i32_i64 r10,tmp39
br $L6
set_label $L7
qemu_ld_i64 r10,loc29,un+leul,0
set_label $L6
"""
ARM = NARROW.replace("set_label $L7\n", "set_label $L7\nmb seq:rr\n")


class HostReplayTests(unittest.TestCase):
    def test_each_host_requires_its_own_read_barrier(self):
        require_narrow_release("OP:\n" + marker(0x50) + NARROW, "amd64")
        require_narrow_release("OP:\n" + marker(0x50) + ARM, "aarch64")
        for trace, host in ((NARROW, "aarch64"), (ARM, "amd64")):
            with self.subTest(host=host), self.assertRaises(ValueError):
                require_narrow_release("OP:\n" + marker(0x50) + trace, host)

    def test_barriers_missing_or_in_the_wrong_arm_are_rejected(self):
        variants = (
            ARM.replace("mb rel:rw+ww\n", ""),
            ARM.replace("mb seq:rr\n", "").replace("br $L6\n", "mb seq:rr\nbr $L6\n"),
            ARM.replace("mb seq:rr\n", "mb seq:rw\n"),
            ARM.replace("mb seq:rr\n", "").replace("set_label $L6\n", "mb seq:rr\nset_label $L6\n"),
        )
        for trace in variants:
            with self.subTest(trace=trace), self.assertRaises(ValueError):
                require_narrow_release("OP:\n" + marker(0x50) + trace, "aarch64")

    def test_labels_and_load_address_must_match(self):
        for before, after in (("gtu,$L7", "gtu,$L8"), ("br $L6", "br $L9"),
                              ("r10,loc29,un+leul", "r10,loc28,un+leul"),
                              ("$0xffffffff,gtu", "$0xfffffffe,gtu")):
            with self.subTest(before=before), self.assertRaises(ValueError):
                require_narrow_release("OP:\n" + marker(0x50) + ARM.replace(before, after), "aarch64")

    def test_matching_text_cannot_cross_instruction_or_translation_block(self):
        first, rest = ARM.split("set_label $L7\n")
        variants = (
            marker(0x60) + ARM,
            marker(0x50) + first + marker(0x60) + "set_label $L7\n" + rest,
            marker(0x50) + first + "OP:\n" + marker(0x50) + "set_label $L7\n" + rest,
            marker(0x50) + ARM + "OP:\n" + marker(0x50) + NARROW,
        )
        for trace in variants:
            with self.subTest(trace=trace), self.assertRaises(ValueError):
                require_narrow_release("OP:\n" + trace, "aarch64")

    def test_fused_barrier_must_be_in_the_helper_arm(self):
        body = "mb rel:rw+ww\nand_i64 psr,psr,$0xfffff9ffffffffff\ncall cloop_fill_st1,$0x0\n"
        require_fused_release("OP:\n" + marker(0x40) + body)
        for trace in (marker(0x30) + body, marker(0x40) + body.replace("call ", marker(0x50) + "call ")):
            with self.subTest(trace=trace), self.assertRaises(ValueError):
                require_fused_release("OP:\n" + trace)


if __name__ == "__main__":
    unittest.main()
