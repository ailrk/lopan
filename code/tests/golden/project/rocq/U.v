Definition twice (x : nat) : nat := x * 2.

Definition outer (x : nat) : nat :=
  let inner := 3 in x + inner.

Local Definition secret (x : nat) : nat := x.
