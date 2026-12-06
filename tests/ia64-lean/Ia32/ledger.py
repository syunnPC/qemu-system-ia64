# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate typed bindings for the scoped IA-32 projections."""

from hashlib import sha256

from check import HERE, ROOT

DECODE = (
    "target/ia64/translate/translate.c", "target/ia64/ia32/translate-adapter.h",
    "target/i386/tcg/translate.c", "target/i386/tcg/decode-new.c.inc", "target/i386/tcg/emit.c.inc",
)
FLAGS = (
    "target/i386/tcg/cc_helper.c", "target/i386/tcg/helper-tcg.h", "target/i386/cpu.h",
    "include/qemu/host-utils.h",
)
OPERATIONS = (*DECODE, "include/tcg/tcg-op.h", "tcg/tcg-op.c")
BRIDGE = (*FLAGS, "target/ia64/ia32/state.c", "target/ia64/cpu.h")
CLAIMS = (
    ("logic-operands", "Primary and grouped IA-32 scalar logic selectors, operand widths, and LOCK acceptance",
     DECODE, "IA64.IA32Logic.rootAndGroup_match", """
∀ (raw modrm : BitVec 8) (default32 override locked : Bool),
  IA64.IA32Logic.cLogicRoute raw modrm (if default32 then 1 else 0)
    (if override then 1 else 0) (if locked then 1 else 0) =
    IA64.IA32Logic.logicForm raw modrm default32 override locked
"""),
    ("logic-value-and", "IA-32 scalar AND and TEST emitter result on resolved operands",
     OPERATIONS, "IA64.IA32Logic.andValue_matches", """
∀ lhs rhs : BitVec 64, IA64.IA32Logic.cAndValue lhs rhs = lhs &&& rhs
"""),
    ("logic-value-or", "IA-32 scalar OR emitter result on resolved operands",
     OPERATIONS, "IA64.IA32Logic.orValue_matches", """
∀ lhs rhs : BitVec 64, IA64.IA32Logic.cOrValue lhs rhs = lhs ||| rhs
"""),
    ("logic-value-xor", "IA-32 scalar XOR emitter and same-register result",
     OPERATIONS, "IA64.IA32Logic.xorValue_matches", """
∀ (lhs rhs : BitVec 64) (sameRegister : Bool),
  IA64.IA32Logic.cXorValue lhs rhs (if sameRegister then 1 else 0) =
    (if sameRegister then 0 else lhs ^^^ rhs)
"""),
    ("logic-flags", "IA-32 scalar logic lazy CF, PF, ZF, SF, and OF at each supported width",
     FLAGS, "IA64.IA32Logic.lazyFlags_match", """
∀ (width : BitVec 2) (result : BitVec 64), width < 3 →
  (IA64.IA32Logic.cLogicFlags width result).setWidth 32 &&& 0x8c5 =
    IA64.IA32Logic.widthLogicFlags width result
"""),
    ("logic-eflag-export", "IA-32 scalar logic flag materialization and IA-64 EFLAG export",
     BRIDGE, "IA64.IA32Logic.bridgeLogicFlags_match", """
∀ (width : BitVec 2) (raw : BitVec 32) (result : BitVec 64), width < 3 →
  IA64.IA32Bridge.cFlagsLeave
    (IA64.IA32Bridge.cFlagRebuild (IA64.IA32Bridge.cFlagOrdinary raw)
      ((IA64.IA32Logic.cLogicFlags width result).setWidth 32) (IA64.IA32Bridge.cFlagDirection raw)) &&& 0x003f7fd7 =
    (raw &&& 0x003f7702) ||| IA64.IA32Logic.widthLogicFlags width result ||| 2
"""),
)


P = "IA64.IA32Logic."
COMPLETION = ("target/ia64/ia32/translate-adapter.h", "target/ia64/ia32/excp_helper.c",
              "target/ia64/ia32/state.c", "target/ia64/cpu.h", "target/i386/cpu.h")
CLAIMS += (
    ("register-index", "IA-32 byte register bank selection and ordinary register identity",
     DECODE, P + "registerIndex_matches",
     f"∀ (width : BitVec 2) (reg : BitVec 3), ({P}cRegisterIndex width reg).setWidth 3 = {P}registerIndex width reg"),
    ("register-read", "IA-32 low-byte, high-byte, word, and doubleword register operands",
     DECODE, P + "registerRead_matches",
     f"∀ (width : BitVec 2) (reg : BitVec 3) (cell : BitVec 64), "
     f"{P}registerValue width 0 ({P}cRegisterRead width reg cell) = {P}registerValue width reg cell"),
    ("register-write", "IA-32 byte, word and doubleword destination register updates",
     DECODE, P + "registerWrite_matches",
     f"∀ (width : BitVec 2) (reg : BitVec 3) (cell value : BitVec 64), "
     f"{P}cRegisterWrite width reg cell value = {P}writeRegister width reg cell value"),
    ("immediate", "IA-32 signed scalar immediate formation after instruction-byte fetch",
     DECODE, P + "immediate_matches",
     f"∀ (width : BitVec 2) (bytes : BitVec 32), width < 3 → {P}cImmediate width bytes = {P}immediateValue width bytes"),
    ("completion-debug", "IA-32 scalar completion debug vector and breakpoint or single-step code",
     COMPLETION, P + "completeDebug_matches",
     f"∀ (psr : BitVec 64) (flags breakpoints : BitVec 32), {P}cCompleteDebug psr flags breakpoints = "
     f"{P}completionDebug psr flags breakpoints"),
    ("completion-eflags", "IA-32 instruction completion clears EFLAGS.RF",
     COMPLETION, P + "completeEflags_matches",
     f"∀ raw : BitVec 32, {P}cCompleteEflags raw = raw.extractLsb' 17 15 ++ 0#1 ++ raw.extractLsb' 0 16"),
    ("completion-psr", "IA-32 instruction completion synchronizes PSR.cpl and clears PSR.id",
     COMPLETION, P + "completePsr_matches",
     f"∀ (psr : BitVec 64) (hflags : BitVec 32), {P}cCompletePsr psr hflags = "
     "psr.extractLsb' 38 26 ++ 0#1 ++ psr.extractLsb' 34 3 ++ hflags.extractLsb' 0 2 ++ psr.extractLsb' 0 32"),
    ("completion-breakpoint-state", "IA-32 completion consumes pending data breakpoint accumulators",
     COMPLETION, P + "completeBreakpoints_matches", f"{P}cCompleteBreakpointState = 0"),
    ("completion-ip", "IA-32 completion trap return IP wraps the CS-relative sum to 32 bits",
     COMPLETION, P + "completeIP_matches",
     f"∀ base nextEip : BitVec 64, {P}cCompleteIP base nextEip = base.setWidth 32 + nextEip.setWidth 32"),
)


MEMORY = (*COMPLETION, "target/ia64/ia32/ia32.h")
CLAIMS += (
    ("memory-alignment", "IA-32 byte/word/doubleword data alignment after memory permission preflight",
     MEMORY, P + "scalarAlignment_matches",
     f"∀ (psr : BitVec 64) (flags : BitVec 32) (cr0 : BitVec 64) (hflags : BitVec 32) "
     f"(addr : BitVec 64) (size : BitVec 8), (size = 1 ∨ size = 2 ∨ size = 4) → "
     f"{P}cScalarAlignment psr flags cr0 hflags addr size = {P}scalarAlignment psr flags cr0 hflags addr size"),
    ("memory-segment-vector", "IA-32 segment descriptor and resolved bounds checks select no fault, Stack Fault or GP Fault",
     MEMORY, P + "segmentVector_matches", f"""
∀ (flags : BitVec 32) (cr0 : BitVec 64) (hflags descriptor : BitVec 32) (seg size access : BitVec 8)
  (withinLower offsetWithinUpper wrap lastWithinUpper lastWithinLimit fullLimit : Bool),
    {P}cSegmentVector flags cr0 hflags descriptor seg size access
      (if withinLower then 1 else 0) (if offsetWithinUpper then 1 else 0) (if wrap then 1 else 0)
      (if lastWithinUpper then 1 else 0) (if lastWithinLimit then 1 else 0) (if fullLimit then 1 else 0) =
    {P}segmentVector flags cr0 hflags descriptor seg size access
      withinLower offsetWithinUpper wrap lastWithinUpper lastWithinLimit fullLimit
"""),
    ("arithmetic-operands", "IA-32 ADD, SUB and CMP operand and LOCK decoding",
     DECODE, P + "arithmeticOperands_matches", f"""
∀ (raw modrm : BitVec 8) (default32 override locked : Bool),
  {P}cArithmeticRoute raw modrm (if default32 then 1 else 0)
    (if override then 1 else 0) (if locked then 1 else 0) =
    {P}arithmeticForm raw modrm default32 override locked
"""),
    ("arithmetic-add-value", "IA-32 unlocked ADD arithmetic on resolved operands",
     OPERATIONS, P + "addValue_matches", f"∀ lhs rhs : BitVec 64, {P}cAddValue lhs rhs = lhs + rhs"),
    ("arithmetic-sub-value", "IA-32 unlocked SUB and CMP arithmetic on resolved operands",
     OPERATIONS, P + "subValue_matches", f"∀ lhs rhs : BitVec 64, {P}cSubValue lhs rhs = lhs - rhs"),
)


CLAIMS += (
    ("modrm-operands", "IA-32 legacy ModRM reg and r/m register numbers and memory marker",
     DECODE, P + "modRMOperands_matches",
     f"∀ modrm : BitVec 8, {P}cModRMOperands modrm = {P}modRMOperands modrm"),
    ("memory-access-plan", "IA-32 translator preflight size and read or write directions for equal-width scalar operands",
     (*MEMORY, "target/i386/tcg/decode-new.c.inc", "target/i386/tcg/translate.c", "include/exec/memop.h"),
     P + "memoryPlan_matches",
     f"∀ (memory : BitVec 3) (width : BitVec 2) (locked : Bool), "
     f"{P}cMemoryPlan memory width (if locked then 1 else 0) = {P}memoryPlan memory width locked"),
    ("memory-lock-intercept", "IA-32 lock helper decision after a successful memory probe for scalar access",
     (*MEMORY, "target/i386/tcg/decode-new.c.inc"), P + "lockOutcome_matches", f"""
∀ (dcr psr : BitVec 64) (flags : BitVec 32) (cr0 : BitVec 64) (hflags : BitVec 32)
    (linear : BitVec 64) (size : BitVec 3) (writeback : Bool),
    (size = 1 ∨ size = 2 ∨ size = 4) →
    {P}cLockOutcome dcr psr flags cr0 hflags linear size (if writeback then 1 else 0) =
      {P}lockOutcome dcr psr flags cr0 hflags linear size writeback
"""),
    ("exception-isr", "IA-32 trap, fault and intercept state publication of the ISR vector, code and debug X bit",
     COMPLETION, P + "exceptionIsr_matches", f"""
∀ (vector code : BitVec 32) (ia32Exception trap : Bool),
    {P}cExceptionIsr vector code (if ia32Exception then 1 else 0) (if trap then 1 else 0) =
      (0#16 ++ vector ++ code.extractLsb' 0 16) |||
        (if ia32Exception && vector == 1 && !trap then 0x100000000 else 0)
"""),
    ("exception-resume-offset", "IA-32 exception resume stores a 32-bit CS-relative offset",
     COMPLETION, P + "exceptionResume_matches",
     f"∀ (nextIp : BitVec 32) (base : BitVec 64), {P}cExceptionResume nextIp base = nextIp - base.setWidth 32"),
)


for width in (8, 16, 32):
    for operation, subtract, desc in (("add", "false", "ADD"), ("sub", "true", "SUB and CMP")):
        CLAIMS += ((
            f"arithmetic-{operation}-carry{width}", f"IA-32 {width}-bit {desc} deferred CF, AF and OF",
            (*OPERATIONS, *FLAGS, "target/i386/tcg/cc_helper_template.h.inc"),
            P + f"{operation}Aco{width}_matches",
            f"∀ lhs rhs : BitVec {width}, {P}c{operation.title()}Aco{width} lhs rhs = "
            f"{P}arithmeticCarryFlags {subtract} lhs rhs",
        ),)


CLAIMS += (
    ("exception-invalid-code", "IA-32 invalid instruction intercept metadata for operand/address size, prefixes and segment",
     (*COMPLETION, "target/i386/tcg/translate.c"), P + "illegalCode_matches", f"""
∀ (length : BitVec 5) (data32 address32 : Bool) (prefixBits : BitVec 3) (segment : BitVec 8),
    (segment.msb = true ∨ segment < 6) →
    {P}cIllegalCode length (if data32 then 1 else 0) (if address32 then 1 else 0) prefixBits segment =
      {P}illegalCode length data32 address32 prefixBits segment
"""),
    ("exception-invalid-iim", "IA-32 invalid instruction opcode bytes packed into CR.iim after fetch",
     (*COMPLETION, "target/i386/tcg/translate.c"), P + "illegalIim_matches",
     f"∀ (bytes : BitVec 64) (length : BitVec 4), {P}cIllegalIim bytes length = {P}opcodeIim bytes length"),
    ("arithmetic-psz", "IA-32 scalar parity, sign and zero flag materialization preserves arithmetic CF, AF and OF",
     FLAGS, P + "pszFlags_matches", f"""
∀ (width : BitVec 2) (result : BitVec 64) (carry : BitVec 3), width < 3 →
    ({P}cPszFlags width result carry).setWidth 32 = {P}packCarry carry ||| {P}widthLogicFlags width result
"""),
    ("logic-data-register-register", "IA-32 unlocked scalar logic register/register data path through result width",
     OPERATIONS, P + "registerRegisterResult_matches", f"""
∀ (operation : BitVec 3) (width : BitVec 2) (lhs rhs : BitVec 3) (left right : BitVec 64),
    (lhs = rhs → left = right) →
    {P}scalarWidth width ({P}emittedLogicResult operation
      ({P}cRegisterRead width lhs left) ({P}cRegisterRead width rhs right) (lhs == rhs)) =
    {P}logicResult operation ({P}registerValue width lhs left) ({P}registerValue width rhs right)
"""),
    ("logic-data-register-immediate", "IA-32 unlocked scalar logic register/immediate data path through result width",
     OPERATIONS, P + "registerImmediateResult_matches", f"""
∀ (operation : BitVec 3) (width immediateWidth : BitVec 2) (lhs : BitVec 3) (left : BitVec 64)
    (encoded : BitVec 32), immediateWidth < 3 →
    {P}scalarWidth width ({P}emittedLogicResult operation
      ({P}cRegisterRead width lhs left) ({P}cImmediate immediateWidth encoded) false) =
    {P}scalarWidth width ({P}logicResult operation
      ({P}registerValue width lhs left) ({P}immediateValue immediateWidth encoded))
"""),
    ("logic-data-register-memory", "IA-32 unlocked scalar logic ordered register and resolved memory lane result",
     OPERATIONS, P + "registerMemoryResult_matches", f"""
∀ (operation : BitVec 3) (width : BitVec 2) (reg : BitVec 3) (cell memory : BitVec 64) (registerLeft : Bool),
    {P}scalarWidth width ({P}emittedLogicResult operation
      (if registerLeft then {P}cRegisterRead width reg cell else memory)
      (if registerLeft then memory else {P}cRegisterRead width reg cell) false) =
    if registerLeft then {P}logicResult operation ({P}registerValue width reg cell) ({P}scalarWidth width memory)
    else {P}logicResult operation ({P}scalarWidth width memory) ({P}registerValue width reg cell)
"""),
    ("logic-data-memory-immediate", "IA-32 unlocked scalar logic resolved memory lane and immediate result",
     OPERATIONS, P + "memoryImmediateResult_matches", f"""
∀ (operation : BitVec 3) (width immediateWidth : BitVec 2) (memory : BitVec 64) (encoded : BitVec 32),
    immediateWidth < 3 →
    {P}scalarWidth width ({P}emittedLogicResult operation memory ({P}cImmediate immediateWidth encoded) false) =
    {P}scalarWidth width ({P}logicResult operation ({P}scalarWidth width memory)
      ({P}immediateValue immediateWidth encoded))
"""),
    ("logic-data-writeback", "IA-32 logical result register writeback including TEST discard",
     DECODE, P + "logicalRegisterWriteback_matches", f"""
∀ (operation : BitVec 3) (width : BitVec 2) (dst : BitVec 3) (prior result : BitVec 64),
    {P}logicWriteback operation width dst prior result =
      if operation = 4 then prior else {P}writeRegister width dst prior ({P}scalarWidth width result)
"""),
)


ADDRESS = (*DECODE, "target/ia64/ia32/excp_helper.c", "target/i386/cpu.h")
CLAIMS += (
    ("address-base-gate", "IA-32 effective address base addition gate for legacy segment selection",
     ADDRESS, P + "addressUsesSegmentBase_matches", f"""
∀ (segment : BitVec 8) (addseg : Bool),
    ({P}cAddressAddsBase segment (if addseg then 1 else 0)).getLsbD 0 =
      (!segment.msb && (addseg || segment == 1 || decide (4 ≤ segment)))
"""),
    ("address-linear16", "IA-32 16-bit effective offset truncation and 32-bit wrap after segment base",
     ADDRESS, P + "linearAddr16_matches",
     f"∀ base offset : BitVec 64, {P}cLinearAddr16 base offset = "
     "base.setWidth 32 + (offset.extractLsb' 0 16).setWidth 32"),
    ("address-linear32", "IA-32 32-bit linear address wrap after segment base",
     ADDRESS, P + "linearAddr32_matches",
     f"∀ base offset : BitVec 64, {P}cLinearAddr32 base offset = base.setWidth 32 + offset.setWidth 32"),
    ("address-offset-recovery", "IA-32 recover a 32-bit segment offset from the linear address",
     ADDRESS, P + "segmentOffset_matches",
     f"∀ (linear : BitVec 32) (base : BitVec 64), {P}cUnsegmentedOffset linear base = linear - base.setWidth 32"),
    ("address-last-offset", "IA-32 32-bit last segment offset from resolved width",
     ADDRESS, P + "segmentLast_matches",
     f"∀ offset size : BitVec 32, {P}cLastOffset offset size = offset + size - 1"),
    ("address-modrm-and-sib", "IA-32 all ModRM/SIB base, index, scale, segment, displacement and length fields",
     ADDRESS, P + "addressParts_matches", f"""
∀ (modrm sib : BitVec 8) (displacement : BitVec 32) (address32 : Bool),
    {P}cAddressParts modrm sib displacement (if address32 then 1 else 0) =
      {P}addressParts modrm sib displacement address32
"""),
)


LOCKED = (*OPERATIONS, "include/exec/memop.h", "include/tcg/tcg-op-mem.h",
          "include/qemu/atomic.h", "tcg/tcg-op-ldst.c", "accel/tcg/atomic_template.h")
for operation, operator in (("And", "&&&"), ("Or", "|||"), ("Xor", "^^^")):
    CLAIMS += ((
        f"logic-locked-{operation.lower()}",
        f"IA-32 locked {operation.upper()} updated-width result on little-endian host or serial RMW",
        LOCKED, P + f"locked{operation}Value_matches", f"""
∀ (width : BitVec 2) (old operand : BitVec 64) (parallel : Bool), width < 3 →
    {P}cLocked{operation} width old operand (if parallel then 1 else 0) =
      {P}scalarWidth width (old {operator} operand)
"""),)


CLAIMS += (
    ("memory-expand-down-upper", "IA-32 descriptor B bit selects the expand-down upper address limit",
     MEMORY, P + "segmentUpper_matches",
     f"∀ descriptor : BitVec 32, {P}cSegmentUpper descriptor = {P}segmentUpper descriptor"),
    ("memory-segment-fault", "IA-32 segment fault vector from the raw linear address, base, limit and descriptor",
     tuple(dict.fromkeys((*MEMORY, *ADDRESS))), P + "segmentFault_matches", f"""
∀ (flags : BitVec 32) (cr0 : BitVec 64) (hflags desc limit linear : BitVec 32)
    (base : BitVec 64) (segment size access : BitVec 8),
    {P}cSegmentFault flags cr0 hflags desc limit linear base segment size access =
      {P}segmentFault flags cr0 hflags desc limit linear base segment size access
"""),
)


FETCH = (*COMPLETION, "target/ia64/cpu.c")
FETCH_PAGE = (*FETCH, "target/ia64/cpu-param.h", "include/exec/target_page.h",
              "target/i386/tcg/decode-new.c.inc")
CLAIMS += (
    ("fetch-integrity", "IA-32 code fetch integrity checks after resolved CS bounds comparisons",
     FETCH, P + "fetchAllowed_matches", f"""
∀ (descriptor flags hflags : BitVec 32) (cr0 cr4 : BitVec 64) (within span : Bool),
    ({P}cFetchAllowed descriptor flags hflags cr0 cr4 (if within then 1 else 0)
      (if span then 1 else 0)).getLsbD 0 = {P}fetchAllowed descriptor flags hflags cr0 cr4 within span
"""),
    ("fetch-breakpoint-pair", "IA-32 code breakpoint address, mask, enable and privilege match for each IBR pair",
     FETCH, P + "fetchBreakPair_matches", f"""
∀ (psr address control : BitVec 64) (ip : BitVec 32),
    {P}cFetchBreakPair psr address control ip =
      ({P}breakpointEnabled psr address control && {P}breakpointAddress address control ip)
"""),
    ("fetch-fault-priority", "IA-32 enabled instruction breakpoint precedes code fetch validity fault at first byte",
     FETCH, P + "fetchFault_matches", f"""
∀ (psr : BitVec 64) (flags : BitVec 32) (hit allowed : Bool),
    {P}cFetchFault psr flags (if hit then 1 else 0) (if allowed then 1 else 0) =
      {P}fetchFault psr flags hit allowed
"""),
    ("fetch-second-page-address", "IA-32 next virtual page address from a 32-bit code-fetch address",
     FETCH_PAGE, P + "fetchSecondPage_matches", f"""
∀ linear : BitVec 32, {P}cFetchSecondPage linear = ((linear.extractLsb' 12 20) + 1) ++ 0#12
"""),
    ("fetch-page-crossing", "IA-32 virtual page crossing by an instruction-byte span up to 15 bytes",
     FETCH_PAGE, P + "fetchCrossing_matches", f"""
∀ (linear : BitVec 32) (size : BitVec 4),
    ({P}cFetchCrossesPage linear size).getLsbD 0 =
      decide (4096 < (linear.extractLsb' 0 12).setWidth 13 + size.setWidth 13)
"""),
    ("fetch-second-page-priority", "IA-32 second-page probe before code limit fault given eligibility checks",
     FETCH_PAGE, P + "fetchProbeGate_matches", f"""
∀ crosses within beyond firstValid spanValid : Bool,
    ({P}cSecondPageProbeGate (if crosses then 1 else 0) (if within then 1 else 0)
      (if beyond then 1 else 0) (if firstValid then 1 else 0) (if spanValid then 1 else 0)).getLsbD 0 =
    (crosses && within && beyond && firstValid && spanValid)
"""),
)


FLAG_CONTROL = tuple(dict.fromkeys((
    *OPERATIONS, *BRIDGE, *COMPLETION, "target/i386/tcg/decode-new.h",
)))
CLAIMS += (
    ("flag-control", "CLC/STC/CMC/CLD/STD legacy byte, TCG flag update, frame and completion EIP",
     FLAG_CONTROL, P + "flagControlFragment", """
open IA64.IA32Logic in
∀ (context : FlagContext) (prefixes : List (BitVec 8)) (opcode : BitVec 8) (state : FlagState),
  context.ia32 = true → context.fetchAdmitted = true → context.psrDfh = false →
  flagLegacyPrefixes prefixes → prefixes.length < 15 → context.savedPc ≠ -1 →
  state.eip.toNat + prefixes.length + 1 < (if context.code32 then 2^32 else 2^16) →
  flagView state.flags → state.eip = context.linearPc.setWidth 32 - context.csBase.setWidth 32 →
  (context.pcRelative = true →
    context.storedEip.setWidth 32 = context.savedPc.setWidth 32 - context.csBase.setWidth 32) →
  cFlagRun context prefixes opcode state =
    sdmFlagRun (context.csBase.setWidth 32) prefixes.length opcode state
"""),
)


def main():
    header = "# SPDX-License-Identifier: GPL-2.0-or-later\n"
    sources = sorted({source for _, _, paths, _, _ in CLAIMS for source in paths})
    contracts = [header]
    proofs = [header, "[source]\n" + "\n".join(
        f'"{source}" = "{sha256((ROOT / source).read_bytes()).hexdigest()}"' for source in sources
    ) + "\n"]
    routes = HERE.parent / "routes.tsv"
    previous = routes.read_text(encoding="utf-8").splitlines()
    keys = {line.split("\t", 1)[0] for line in previous}
    for name, summary, files, theorem, statement in CLAIMS:
        key = "route:tcg-ia32-" + name
        if key not in keys:
            previous.append("\t".join((key, summary, *files)))
        contracts.append(f'''[contract."{key}"]
check = "ia32-logic"
module = "Ia32.LogicImplementation"
statement = """{statement}"""
''')
        bindings = ", ".join(f'"{file}"' for file in files)
        proofs.append(f'''[proof."{key}"]
theorem = "{theorem}"
sources = [ {bindings} ]
''')
    routes.write_text("\n".join(previous) + "\n", encoding="utf-8")
    (HERE / "contracts.toml").write_text("\n".join(contracts), encoding="utf-8")
    (HERE / "proofs.toml").write_text("\n".join(proofs), encoding="utf-8")


if __name__ == "__main__":
    main()
