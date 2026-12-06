/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Alu

open IA64Slot

-- At fixed RI the front end can swap just the two changing bits. With
-- no cached RI, clear the field and install the new value directly.
def riShape (known : Option IA64Slot.Word) (next : IA64Slot.Word) : Effect :=
  let clear := Effect.write .psr (.band (.input .psr) (.literal 0xfffff9ffffffffff))
  match known with
  | none =>
    if next = 0 then clear
    else .sequence clear (.write .psr (.bor (.input .psr) (.literal (next <<< 41#64))))
  | some prior =>
    if next = prior then .nop
    else .write .psr (.bxor (.input .psr) (.literal ((prior ^^^ next) <<< 41#64)))

theorem riShape_matches (known : Option IA64Slot.Word) (next : IA64Slot.Word) :
    emitRI known next = riShape known next := by
  cases known with
  | none => rfl
  | some prior =>
    by_cases same : next = prior
    · simp only [emitRI, riShape, if_pos same, if_pos (Eq.symm same)]
    · have opposite : ¬ prior = next := fun equal => same equal.symm
      simp only [emitRI, riShape, if_neg same, if_neg opposite]

def advanceShape (known : Option IA64Slot.Word) (bundle : IA64Slot.Word) (slot : IA64Slot.Slot) : Effect :=
  let successor := SDM.successor bundle slot false
  let update := riShape known successor.slot
  match slot with
  | .third => .sequence update (.write .ip (.literal successor.bundle))
  | _ => update

theorem advanceShape_matches (known : Option IA64Slot.Word) (bundle : IA64Slot.Word)
    (slot : IA64Slot.Slot) :
    emitAdvance known bundle slot false = advanceShape known bundle slot := by
  cases slot <;> simp [emitAdvance, advanceShape, IA64Slot.Slot.number,
    SDM.successor, riShape_matches]

def successShape (known : Option Bool) (record track : Bool) (bundle : IA64Slot.Word) : Effect :=
  let write := Effect.write .history (.literal (bundle &&& 0xfffffffffffffff0))
  let history :=
    match record, known with
    | true, some true => write
    | true, none => Effect.ifNonzero (.band (.input .psr) (.literal 8192)) write
    | _, _ => .nop
  .sequence history (if track then .ifNonzero (.input .savedSuppression) .clearSuppression else .nop)

theorem successShape_matches (known : Option Bool) (record track : Bool) (bundle : IA64Slot.Word) :
    emitSuccess known record track bundle = successShape known record track bundle := by
  cases record <;> cases known with
  | none => rfl
  | some force => cases force <;> rfl

def trapShape (control : State) (dynamic step virtual va pa : Bool)
    (bundle : IA64Slot.Word) (slot : IA64Slot.Slot) : Effect :=
  if dynamic || step || !(if virtual then va else pa) then
    .native (SDM.trapPayload control bundle slot false)
  else .nop

theorem trapShape_matches (control : State) (dynamic step virtual va pa : Bool)
    (bundle : IA64Slot.Word) (slot : IA64Slot.Slot) :
    emitNative control false dynamic step virtual va pa bundle slot false =
      trapShape control dynamic step virtual va pa bundle slot := by
  cases slot <;> simp [emitNative, trapShape, SDM.trapPayload, SDM.successor, SDM.completionSlot,
    IA64Slot.Slot.number] <;> rfl

def controlShapeMatches :=
  And.intro (And.intro riShape_matches advanceShape_matches)
    (And.intro successShape_matches trapShape_matches)

end IA64Alu
