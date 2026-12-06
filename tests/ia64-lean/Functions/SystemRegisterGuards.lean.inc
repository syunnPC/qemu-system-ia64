/- SPDX-License-Identifier: GPL-2.0-or-later -/
namespace SystemRegisterGuards

abbrev Register := BitVec 7

def cARReserved (iUnit writing hasRuc : Bool) (r : Register) : Bool :=
  if decide (r = 45#7) && !hasRuc then true
  else if iUnit then decide (r ≤ 47 ∨ 67 ≤ r ∧ r ≤ 111)
  else if (8 ≤ r && r ≤ 15) || decide (r = 20#7) || (22 ≤ r && r ≤ 23) ||
      decide (r = 31#7) || (33 ≤ r && r ≤ 35) || (37 ≤ r && r ≤ 39) ||
      (41 ≤ r && r ≤ 43) || (46 ≤ r && r ≤ 47) || (64 ≤ r && r ≤ 111)
    then true
    else writing && decide (r = 17#7)

def arAllowed (iUnit writing hasRuc : Bool) (r : Register) : Bool :=
  let allocated := if iUnit then (48 ≤ r && r ≤ 66) || 112 ≤ r
    else r ≤ 7 || (16 ≤ r && r ≤ 19) || decide (r = 21#7) || (24 ≤ r && r ≤ 30) ||
      decide (r = 32#7) || decide (r = 36#7) || decide (r = 40#7) || decide (r = 44#7) || decide (r = 45#7) ||
      (48 ≤ r && r ≤ 63) || 112 ≤ r
  allocated && (decide (r ≠ 17#7) || iUnit || !writing) && (decide (r ≠ 45#7) || hasRuc)

theorem arGuardPublication (iUnit writing hasRuc : Bool) (r : Register) :
    cARReserved iUnit writing hasRuc r = !arAllowed iUnit writing hasRuc r := by
  unfold cARReserved arAllowed
  bv_decide

def cARValidate (writing : Bool) (r : Register) : Bool :=
  if writing then decide (r = 16#7) || decide (r = 18#7) || decide (r = 19#7) || decide (r = 40#7) || decide (r = 64#7) ||
    decide (r = 27#7) || r ≤ 7 || decide (r = 44#7) || decide (r = 45#7)
  else !(decide (r ≠ 18#7) && decide (r ≠ 19#7) && decide (r ≠ 44#7) && decide (r ≠ 45#7))

def arValidate (writing : Bool) (r : Register) : Bool :=
  decide (r = 18#7) || decide (r = 19#7) || decide (r = 44#7) || decide (r = 45#7) ||
    (writing && (r ≤ 7 || decide (r = 16#7) || decide (r = 27#7) || decide (r = 40#7) || decide (r = 64#7)))

theorem arValidationPublication (writing : Bool) (r : Register) :
    cARValidate writing r = arValidate writing r := by
  unfold cARValidate arValidate
  bv_decide

def cCRReserved (r : Register) : Bool :=
  (3 ≤ r && r ≤ 7) || (10 ≤ r && r ≤ 15) || decide (r = 18#7) ||
    (26 ≤ r && r ≤ 63) || (75 ≤ r && r ≤ 79) || 82 ≤ r

def crAllocated (r : Register) : Bool :=
  r ≤ 2 || decide (r = 8#7) || decide (r = 9#7) || decide (r = 16#7) || decide (r = 17#7) ||
    (19 ≤ r && r ≤ 25) || (64 ≤ r && r ≤ 74) || decide (r = 80#7) || decide (r = 81#7)

theorem crGuardPublication (r : Register) : cCRReserved r = !crAllocated r := by
  unfold cCRReserved crAllocated
  bv_decide

def cCRReadOnly (r : Register) : Bool :=
  decide (r = 65#7) || decide (r = 68#7) || decide (r = 69#7) || decide (r = 70#7) || decide (r = 71#7)

theorem crReadOnlyPublication (r : Register) :
    cCRReadOnly r = (decide (r = 65#7) || (68 ≤ r && r ≤ 71)) := by
  unfold cCRReadOnly
  bv_decide

def cCRClock (r : Register) : Bool := decide (r = 1#7) || decide (r = 72#7)

def cCRExit (r : Register) : Bool :=
  decide (r = 1#7) || decide (r = 2#7) || decide (r = 8#7) || decide (r = 66#7) || decide (r = 67#7) || decide (r = 72#7) || decide (r = 74#7)

theorem crClockExitPublication (r : Register) : cCRClock r = true → cCRExit r = true := by
  unfold cCRClock cCRExit
  bv_decide


open IA64GenericTail (Abi Operand Ref Operation)

inductive Validator where
  | ar | cr

def cValidation (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : Validator) (num : Register) (writing : Bool) (value : Ref)
    (ip raw : BitVec 64) (slot : BitVec 32) : List Operation :=
  let wrapper := match kind with
    | .ar => IA64HelperEmitters.compiled_validate_ar_access host
    | .cr => IA64HelperEmitters.compiled_validate_cr_access host
  let inputs := [Ref.env, value, .i32 (num.zeroExtend 32), .i32 (if writing then 1 else 0),
    .i64 ip, .i64 raw, .i32 slot]
  let handles := match kind with
    | .ar => inputs
    | .cr => Ref.systemRead site :: inputs
  let operand := fun field : IA64HelperEmitters.Operand =>
    Operand.mk field.conversion (handles[field.parameter]?.getD .env)
  IA64GenericTail.cAppendCall abi site (wrapper.result.map operand).toList
    (wrapper.inputs.map operand) wrapper.metadata

def validation (abi : Abi) (site : Nat) (kind : Validator) (num : Register)
    (writing : Bool) (value : Ref) (ip raw : BitVec 64) (slot : BitVec 32) : List Operation :=
  let args : List Operand := [⟨.ptr, .env⟩, ⟨.i64, value⟩, ⟨.i32, .i32 (num.zeroExtend 32)⟩,
    ⟨.i32, .i32 (if writing then 1 else 0)⟩, ⟨.i64, .i64 ip⟩, ⟨.i64, .i64 raw⟩, ⟨.i32, .i32 slot⟩]
  match kind with
  | .ar => IA64GenericTail.appendCall abi site [] args
      ⟨"helper_info_validate_ar_access", "helper_validate_ar_access",
       "void (CPUArchState *, uint64_t, uint32_t, uint32_t, uint64_t, uint64_t, uint32_t)",
       "validate_ar_access", 5383472, 0⟩
  | .cr => IA64GenericTail.appendCall abi site [⟨.i64, .systemRead site⟩] args
      ⟨"helper_info_validate_cr_access", "helper_validate_cr_access",
       "uint64_t (CPUArchState *, uint64_t, uint32_t, uint32_t, uint64_t, uint64_t, uint32_t)",
       "validate_cr_access", 5383476, 0⟩

theorem validationPublication (host : IA64HelperEmitters.Host) (abi : Abi) (site : Nat)
    (kind : Validator) (num : Register) (writing : Bool) (value : Ref)
    (ip raw : BitVec 64) (slot : BitVec 32) :
    cValidation host abi site kind num writing value ip raw slot =
      validation abi site kind num writing value ip raw slot := by
  cases host <;> cases kind <;> simp only [cValidation, IA64GenericTail.callPublication] <;> rfl

@MODELS@

theorem resourceCounterUnavailable (features : BitVec 64)
    (member : features ∈ cModelCpuidFeatures) : features.getLsbD @RU@ = false := by
  have noneAdvertise : ∀ row ∈ cModelCpuidFeatures, (row : BitVec 64).getLsbD @RU@ = false := by
    simp only [cModelCpuidFeatures, List.mem_cons, List.not_mem_nil, or_false]
    rintro row (rfl | rfl | rfl) <;> decide
  exact noneAdvertise features member

theorem resourceCounterReserved (features : BitVec 64)
    (member : features ∈ cModelCpuidFeatures) (iUnit writing : Bool) :
    cARReserved iUnit writing (features.getLsbD @RU@) 45#7 = true := by
  rw [resourceCounterUnavailable features member]
  rfl

end SystemRegisterGuards
