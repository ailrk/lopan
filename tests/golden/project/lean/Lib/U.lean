def twice (x : Nat) : Nat := x * 2

def outer (x : Nat) : Nat :=
  let inner := 3
  x + inner

private def secret (x : Nat) : Nat := x
