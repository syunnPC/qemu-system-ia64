/- SPDX-License-Identifier: GPL-2.0-or-later -/

namespace IA64Compare

inductive Relation where
  | eq | ne | lt | le | gt | ge | ltu | leu | gtu | geu
  deriving DecidableEq

inductive InputWidth where
  | full64 | signed32 | unsigned32
  deriving DecidableEq

inductive Update where
  | complement | andBoth | orBoth | orAndComplement
  deriving DecidableEq

structure Recipe where
  relation : Relation
  width : InputWidth
  immediate : Bool
  update : Update
  deriving DecidableEq

end IA64Compare
