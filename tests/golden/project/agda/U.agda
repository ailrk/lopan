module U where

open import Agda.Builtin.Nat

twice : Nat -> Nat
twice x = x + x

outer : Nat -> Nat
outer x = inner x
  where
    inner : Nat -> Nat
    inner y = y

private
  secret : Nat -> Nat
  secret x = x
