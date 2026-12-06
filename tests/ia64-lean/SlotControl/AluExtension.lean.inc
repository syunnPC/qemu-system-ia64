/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open FullDecodeImplementation FullDecodeSpec

inductive ExtensionOpcode where
  | SXT1 | SXT2 | SXT4 | ZXT1 | ZXT2 | ZXT4
  deriving DecidableEq

structure Extension where
  signed : Bool
  width : Nat
  deriving DecidableEq

def extensionFormat : ExtensionOpcode → Form
  | .SXT1 => .iMisc (.extend 20)
  | .SXT2 => .iMisc (.extend 21)
  | .SXT4 => .iMisc (.extend 22)
  | .ZXT1 => .iMisc (.extend 16)
  | .ZXT2 => .iMisc (.extend 17)
  | .ZXT4 => .iMisc (.extend 18)

def extensionSpec : ExtensionOpcode → Extension
  | .SXT1 => ⟨true, 8⟩
  | .SXT2 => ⟨true, 16⟩
  | .SXT4 => ⟨true, 32⟩
  | .ZXT1 => ⟨false, 8⟩
  | .ZXT2 => ⟨false, 16⟩
  | .ZXT4 => ⟨false, 32⟩

def extensionDecode : ExtensionOpcode → Word → Word → Word → BitVec 2 → Observation
  | .SXT1 => bundleSXT1
  | .SXT2 => bundleSXT2
  | .SXT4 => bundleSXT4
  | .ZXT1 => bundleZXT1
  | .ZXT2 => bundleZXT2
  | .ZXT4 => bundleZXT4

theorem extensionDecode_complete (tag : ExtensionOpcode) :
    BundleContract reservedUnit mUnit iUnit bUnit fUnit lUnit xUnit
      (extensionFormat tag) (extensionDecode tag) := by
  cases tag
  · exact SXT1_complete
  · exact SXT2_complete
  · exact SXT4_complete
  · exact ZXT1_complete
  · exact ZXT2_complete
  · exact ZXT4_complete

def extensionFields (tag : ExtensionOpcode) (raw : Slot) (address : Word)
    (index : BitVec 2) : IA64Tcg.Slot :=
  emittedRecord (aRecord (extensionFormat tag) iUnit raw address (index.zeroExtend 8))

-- I29 copies just r3's NaT. The emitter publishes either the target's
-- generic extract variant or the width-specific portable sequence.
def extendValueSpec (caps : ValueCapabilities) (canSign : Nat → Bool)
    (extension : Extension) (dst src : ValueArgument) : List IrValueInsn :=
  let length := BitVec.ofNat 64 extension.width
  let shift := (64#64 - length)
  match extension.signed with
  | false =>
    if caps.supportsLowExtract extension.width then
      [⟨.extract, [dst, src, .immediate 0, .immediate length]⟩]
    else [⟨.and, [dst, src, .constant ((1#64 <<< length) - 1)]⟩]
  | true =>
    if canSign extension.width then [⟨.sextract, [dst, src, .immediate 0, .immediate length]⟩]
    else [⟨.shl, [dst, src, .constant shift]⟩, ⟨.sar, [dst, dst, .constant shift]⟩]

end IA64Alu
