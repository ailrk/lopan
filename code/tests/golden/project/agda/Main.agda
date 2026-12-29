module Main where

open import Agda.Builtin.Nat
open import U

area : Nat -> Nat
area n = twice n + inner n + secret n + dup n

shadow : Nat -> Nat
shadow twice = twice + 1
