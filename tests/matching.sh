#!/bin/sh
# matching.sh LOPAN: how names are matched, the same cases in every language.
#
# Each language gets one small project:
#   util   twice (public); outer, with inner defined inside its body;
#          secret, private to its file (where the language has privacy)
#   main   imports util in the language's own way; area calls twice, inner,
#          secret and dup; shadow has a parameter named twice and uses it
#   a/, b/ each define dup, and neither is imported
# and the same checks:
#   1. the call through the import is found
#   2. inner does not leak out of outer
#   3. the parameter hides twice
#   4. secret is not seen from another file
#   5. dup is not matched, or only as a guess
# A language that fails one of these needs a rule (lang/LANG.scm, or the
# core when it is true of every language); see docs/frontends.md.
set -eu
lopan=$(realpath "$1")
t=$(mktemp -d)
export XDG_CACHE_HOME="$t/cache" XDG_STATE_HOME="$t/state" XDG_CONFIG_HOME="$t/config"
trap '[ -n "${KEEP:-}" ] && { cp "$t/m.idx" "$KEEP.idx"; rm -rf "$KEEP.tree"; cp -r "$m" "$KEEP.tree"; }; rm -rf "$t"' EXIT
fails=0
ok()   { printf 'ok    %s\n' "$1"; }
fail() { printf 'FAIL  %s\n' "$1"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else fail "$1"; fi; }
has()  { grep -qP "$2" "$1"; }

m=$t/m
f() { mkdir -p "$(dirname "$m/$1")"; cat > "$m/$1"; }    # path; the text on stdin

# ---- C ----
f c/u.h <<'X'
int twice(int x);
int outer(int x);
X
f c/u.c <<'X'
#include "u.h"
static int secret(int x) { return x; }
int twice(int x) { return x * 2; }
int outer(int x) {
    enum { inner = 3 };
    return x + inner;
}
X
f c/main.c <<'X'
#include "u.h"
int area(int n) { return twice(n) + inner + secret(n) + dup(n); }
int shadow(int twice) { return twice + 1; }
X
f c/a/d.c <<'X'
int dup(int x) { return x; }
X
f c/b/d.c <<'X'
int dup(int x) { return x; }
X

# ---- C++ ----
f cpp/u.hpp <<'X'
int twice(int x);
int outer(int x);
X
f cpp/u.cpp <<'X'
#include "u.hpp"
static int secret(int x) { return x; }
int twice(int x) { return x * 2; }
int outer(int x) {
    enum { inner = 3 };
    return x + inner;
}
X
f cpp/main.cpp <<'X'
#include "u.hpp"
int area(int n) { return twice(n) + inner + secret(n) + dup(n); }
int shadow(int twice) { return twice + 1; }
X
f cpp/a/d.cpp <<'X'
int dup(int x) { return x; }
X
f cpp/b/d.cpp <<'X'
int dup(int x) { return x; }
X

# ---- JavaScript ----
f js/u.js <<'X'
export function twice(x) { return x * 2; }
export function outer(x) {
  function inner(y) { return y; }
  return inner(x);
}
function secret(x) { return x; }
X
f js/main.js <<'X'
import { twice } from './u.js';
export function area(n) { return twice(n) + inner(n) + secret(n) + dup(n); }
export function shadow(twice) { return twice + 1; }
X
f js/a/d.js <<'X'
export function dup(x) { return x; }
X
f js/b/d.js <<'X'
export function dup(x) { return x; }
X

# ---- TypeScript ----
f ts/u.ts <<'X'
export function twice(x: number): number { return x * 2; }
export function outer(x: number): number {
  function inner(y: number): number { return y; }
  return inner(x);
}
function secret(x: number): number { return x; }
X
f ts/main.ts <<'X'
import { twice } from './u';
export function area(n: number): number { return twice(n) + inner(n) + secret(n) + dup(n); }
export function shadow(twice: number): number { return twice + 1; }
X
f ts/a/d.ts <<'X'
export function dup(x: number): number { return x; }
X
f ts/b/d.ts <<'X'
export function dup(x: number): number { return x; }
X

# ---- Python ----
f py/u.py <<'X'
def twice(x):
    return x * 2


def outer(x):
    def inner(y):
        return y
    return inner(x)


def _secret(x):
    return x
X
f py/main.py <<'X'
from u import twice


def area(n):
    return twice(n) + inner(n) + _secret(n) + dup(n)


def shadow(twice):
    return twice + 1
X
f py/a/d.py <<'X'
def dup(x):
    return x
X
f py/b/d.py <<'X'
def dup(x):
    return x
X

# ---- Go ----
f go/go.mod <<'X'
module example.com/m
X
f go/util/util.go <<'X'
package util

func Twice(x int) int { return x * 2 }

func Outer(x int) int {
	const inner = 3
	return x + inner
}

func secret(x int) int { return x }
X
f go/main.go <<'X'
package main

import "example.com/m/util"

func area(n int) int { return util.Twice(n) + inner + secret(n) + Dup(n) }

func shadow(Twice int) int { return Twice + 1 }
X
f go/a/d.go <<'X'
package a

func Dup(x int) int { return x }
X
f go/b/d.go <<'X'
package b

func Dup(x int) int { return x }
X

# ---- Java ----
f java/app/util/U.java <<'X'
package app.util;
public class U {
    public static int twice(int x) { return x * 2; }
    public static int outer(int x) {
        int inner = 3;
        return x + inner;
    }
    private static int secret(int x) { return x; }
}
X
f java/app/Main.java <<'X'
package app;
import app.util.U;
public class Main {
    static int area(int n) { return U.twice(n) + inner + U.secret(n) + dup(n); }
    static int shadow(int twice) { return twice + 1; }
}
X
f java/a/D.java <<'X'
package a;
public class D { public static int dup(int x) { return x; } }
X
f java/b/D.java <<'X'
package b;
public class D { public static int dup(int x) { return x; } }
X

# ---- Kotlin ----
f kt/util/U.kt <<'X'
package app.util

fun twice(x: Int): Int = x * 2

fun outer(x: Int): Int {
    fun inner(y: Int): Int = y
    return inner(x)
}

private fun secret(x: Int): Int = x
X
f kt/Main.kt <<'X'
package app

import app.util.twice

fun area(n: Int): Int = twice(n) + inner(n) + secret(n) + dup(n)

fun shadow(twice: Int): Int = twice + 1
X
f kt/a/D.kt <<'X'
package a
fun dup(x: Int): Int = x
X
f kt/b/D.kt <<'X'
package b
fun dup(x: Int): Int = x
X

# ---- C# ----
f cs/Util/U.cs <<'X'
namespace App.Util {
    public static class U {
        public static int Twice(int x) { return x * 2; }
        public static int Outer(int x) {
            int Inner(int y) { return y; }
            return Inner(x);
        }
        private static int Secret(int x) { return x; }
    }
}
X
f cs/Main.cs <<'X'
using App.Util;
namespace App {
    public static class Main {
        public static int Area(int n) { return U.Twice(n) + Inner(n) + U.Secret(n) + Dup(n); }
        public static int Shadow(int Twice) { return Twice + 1; }
    }
}
X
f cs/A/D.cs <<'X'
namespace A { public static class D { public static int Dup(int x) { return x; } } }
X
f cs/B/D.cs <<'X'
namespace B { public static class D { public static int Dup(int x) { return x; } } }
X

# ---- Rust ----
f rs/u.rs <<'X'
pub fn twice(x: i32) -> i32 { x * 2 }

pub fn outer(x: i32) -> i32 {
    fn inner(y: i32) -> i32 { y }
    inner(x)
}

fn secret(x: i32) -> i32 { x }
X
f rs/main.rs <<'X'
mod u;
mod a;
mod b;
use u::twice;

fn area(n: i32) -> i32 { twice(n) + inner(n) + secret(n) + dup(n) }

fn shadow(twice: i32) -> i32 { twice + 1 }

fn main() { area(1); shadow(1); }
X
f rs/a.rs <<'X'
pub fn dup(x: i32) -> i32 { x }
X
f rs/b.rs <<'X'
pub fn dup(x: i32) -> i32 { x }
X

# ---- Ruby (no privacy for plain functions) ----
f rb/u.rb <<'X'
def twice(x)
  x * 2
end

def outer(x)
  inner = ->(y) { y }
  inner.call(x)
end
X
f rb/main.rb <<'X'
require_relative 'u'

def area(n)
  twice(n) + inner(n) + dup(n)
end

def shadow(twice)
  twice + 1
end
X
f rb/a/d.rb <<'X'
def dup(x)
  x
end
X
f rb/b/d.rb <<'X'
def dup(x)
  x
end
X

# ---- Lua ----
f lua/u.lua <<'X'
local M = {}

function M.twice(x) return x * 2 end

function M.outer(x)
  local function inner(y) return y end
  return inner(x)
end

local function secret(x) return x end

return M
X
f lua/main.lua <<'X'
local u = require("u")

local function area(n)
  return u.twice(n) + inner(n) + secret(n) + dup(n)
end

local function shadow(twice)
  return twice + 1
end
X
f lua/a/d.lua <<'X'
function dup(x) return x end
X
f lua/b/d.lua <<'X'
function dup(x) return x end
X

# ---- Zig ----
f zig/u.zig <<'X'
pub fn twice(x: i32) i32 {
    return x * 2;
}

pub fn outer(x: i32) i32 {
    const inner = 3;
    return x + inner;
}

fn secret(x: i32) i32 {
    return x;
}
X
f zig/main.zig <<'X'
const u = @import("u.zig");

fn area(n: i32) i32 {
    return u.twice(n) + inner + u.secret(n) + dup(n);
}

fn shadow(twice: i32) i32 {
    return twice + 1;
}
X
f zig/a/d.zig <<'X'
pub fn dup(x: i32) i32 {
    return x;
}
X
f zig/b/d.zig <<'X'
pub fn dup(x: i32) i32 {
    return x;
}
X

# ---- OCaml (privacy: what u.mli leaves out) ----
f ml/u.ml <<'X'
let twice x = x * 2

let outer x =
  let inner y = y in
  inner x

let secret x = x
X
f ml/u.mli <<'X'
val twice : int -> int
val outer : int -> int
X
f ml/main.ml <<'X'
let area n = U.twice n + inner n + U.secret n + dup n

let shadow twice = twice + 1
X
f ml/a/d.ml <<'X'
let dup x = x
X
f ml/b/d.ml <<'X'
let dup x = x
X

# ---- Haskell (privacy: the export list) ----
f hs/U.hs <<'X'
module U (twice, outer) where

twice :: Int -> Int
twice x = x * 2

outer :: Int -> Int
outer x = inner x
  where
    inner y = y

secret :: Int -> Int
secret x = x
X
f hs/Main.hs <<'X'
module Main where

import U

area :: Int -> Int
area n = twice n + inner n + secret n + dup n

shadow :: Int -> Int
shadow twice = twice + 1
X
f hs/A/D.hs <<'X'
module A.D where

dup :: Int -> Int
dup x = x
X
f hs/B/D.hs <<'X'
module B.D where

dup :: Int -> Int
dup x = x
X

# ---- Scheme (no privacy without libraries) ----
f scm/u.scm <<'X'
(define (twice x) (* x 2))
(define (outer x)
  (define (inner y) y)
  (inner x))
X
f scm/main.scm <<'X'
(load "u.scm")
(define (area n) (+ (twice n) (inner n) (dup n)))
(define (shadow twice) (+ twice 1))
X
f scm/a/d.scm <<'X'
(define (dup x) x)
X
f scm/b/d.scm <<'X'
(define (dup x) x)
X

# ---- Racket (privacy: what provide leaves out) ----
f rkt/u.rkt <<'X'
#lang racket
(provide twice outer)
(define (twice x) (* x 2))
(define (outer x)
  (define (inner y) y)
  (inner x))
(define (secret x) x)
X
f rkt/main.rkt <<'X'
#lang racket
(require "u.rkt")
(define (area n) (+ (twice n) (inner n) (secret n) (dup n)))
(define (shadow twice) (+ twice 1))
X
f rkt/a/d.rkt <<'X'
#lang racket
(provide dup)
(define (dup x) x)
X
f rkt/b/d.rkt <<'X'
#lang racket
(provide dup)
(define (dup x) x)
X

# ---- Common Lisp (no privacy without packages) ----
f lisp/u.lisp <<'X'
(defun twice (x) (* x 2))
(defun outer (x)
  (flet ((inner (y) y))
    (inner x)))
X
f lisp/main.lisp <<'X'
(load "u.lisp")
(defun area (n) (+ (twice n) (inner n) (dup n)))
(defun shadow (twice) (+ twice 1))
X
f lisp/a/d.lisp <<'X'
(defun dup (x) x)
X
f lisp/b/d.lisp <<'X'
(defun dup (x) x)
X

# ---- Clojure ----
f clj/app/u.clj <<'X'
(ns app.u)
(defn twice [x] (* x 2))
(defn outer [x]
  (letfn [(inner [y] y)]
    (inner x)))
(defn- secret [x] x)
X
f clj/app/main.clj <<'X'
(ns app.main
  (:require [app.u :refer [twice]]))
(defn area [n] (+ (twice n) (inner n) (secret n) (dup n)))
(defn shadow [twice] (+ twice 1))
X
f clj/a/d.clj <<'X'
(ns a.d)
(defn dup [x] x)
X
f clj/b/d.clj <<'X'
(ns b.d)
(defn dup [x] x)
X

# ---- Elixir ----
f ex/u.ex <<'X'
defmodule App.U do
  def twice(x), do: x * 2

  def outer(x) do
    inner = fn y -> y end
    inner.(x)
  end

  defp secret(x), do: x
end
X
f ex/main.ex <<'X'
defmodule App.Main do
  import App.U

  def area(n), do: twice(n) + inner(n) + secret(n) + dup(n)

  def shadow(twice), do: twice + 1
end
X
f ex/a/d.ex <<'X'
defmodule A.D do
  def dup(x), do: x
end
X
f ex/b/d.ex <<'X'
defmodule B.D do
  def dup(x), do: x
end
X

# ---- PHP (no privacy for plain functions) ----
f php/u.php <<'X'
<?php
function twice($x) { return $x * 2; }
function outer($x) {
    $inner = function ($y) { return $y; };
    return $inner($x);
}
X
f php/main.php <<'X'
<?php
require_once "u.php";
function area($n) { return twice($n) + inner($n) + dup($n); }
function shadow($twice) { return $twice + 1; }
X
f php/a/d.php <<'X'
<?php
function dup($x) { return $x; }
X
f php/b/d.php <<'X'
<?php
function dup($x) { return $x; }
X

# ---- Scala ----
f scala/util/U.scala <<'X'
package app.util

object U {
  def twice(x: Int): Int = x * 2
  def outer(x: Int): Int = {
    def inner(y: Int): Int = y
    inner(x)
  }
  private def secret(x: Int): Int = x
}
X
f scala/Main.scala <<'X'
package app

import app.util.U

object Main {
  def area(n: Int): Int = U.twice(n) + inner(n) + U.secret(n) + dup(n)
  def shadow(twice: Int): Int = twice + 1
}
X
f scala/a/D.scala <<'X'
package a
object D { def dup(x: Int): Int = x }
X
f scala/b/D.scala <<'X'
package b
object D { def dup(x: Int): Int = x }
X

# ---- Swift ----
f swift/U.swift <<'X'
func twice(_ x: Int) -> Int { return x * 2 }

func outer(_ x: Int) -> Int {
    func inner(_ y: Int) -> Int { return y }
    return inner(x)
}

private func secret(_ x: Int) -> Int { return x }
X
f swift/main.swift <<'X'
func area(_ n: Int) -> Int { return twice(n) + inner(n) + secret(n) + dup(n) }

func shadow(_ twice: Int) -> Int { return twice + 1 }
X
f swift/a/D.swift <<'X'
func dup(_ x: Int) -> Int { return x }
X
f swift/b/D.swift <<'X'
func dup(_ x: Int) -> Int { return x }
X

# ---- shell (no privacy) ----
f sh/u.sh <<'X'
twice() { echo $(( $1 * 2 )); }
outer() {
  inner() { echo "$1"; }
  inner "$1"
}
X
f sh/main.sh <<'X'
. ./u.sh
area() { twice 1; inner 1; dup 1; }
shadow() { local twice=1; echo "$twice"; }
X
f sh/a/d.sh <<'X'
dup() { echo "$1"; }
X
f sh/b/d.sh <<'X'
dup() { echo "$1"; }
X

# ---- Lean ----
f lean/Lib/U.lean <<'X'
def twice (x : Nat) : Nat := x * 2

def outer (x : Nat) : Nat :=
  let inner := 3
  x + inner

private def secret (x : Nat) : Nat := x
X
f lean/Main.lean <<'X'
import Lib.U

def area (n : Nat) : Nat := twice n + inner + secret n + dup n

def shadow (twice : Nat) : Nat := twice + 1
X
f lean/A/D.lean <<'X'
def dup (x : Nat) : Nat := x
X
f lean/B/D.lean <<'X'
def dup (x : Nat) : Nat := x
X

# ---- Rocq ----
f rocq/U.v <<'X'
Definition twice (x : nat) : nat := x * 2.

Definition outer (x : nat) : nat :=
  let inner := 3 in x + inner.

Local Definition secret (x : nat) : nat := x.
X
f rocq/Main.v <<'X'
Require Import U.

Definition area (n : nat) : nat := twice n + inner + secret n + dup n.

Definition shadow (twice : nat) : nat := twice + 1.
X
f rocq/A/D.v <<'X'
Definition dup (x : nat) : nat := x.
X
f rocq/B/D.v <<'X'
Definition dup (x : nat) : nat := x.
X

# ---- Agda ----
f agda/U.agda <<'X'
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
X
f agda/Main.agda <<'X'
module Main where

open import Agda.Builtin.Nat
open import U

area : Nat -> Nat
area n = twice n + inner n + secret n + dup n

shadow : Nat -> Nat
shadow twice = twice + 1
X
f agda/A/D.agda <<'X'
module A.D where

open import Agda.Builtin.Nat

dup : Nat -> Nat
dup x = x
X
f agda/B/D.agda <<'X'
module B.D where

open import Agda.Builtin.Nat

dup : Nat -> Nat
dup x = x
X

# ---- Nix (no privacy) ----
f nix/u.nix <<'X'
{
  twice = x: x * 2;
  outer = x:
    let inner = 3;
    in x + inner;
}
X
f nix/main.nix <<'X'
let
  u = import ./u.nix;
in
{
  area = n: u.twice n + inner + dup n;
  shadow = twice: twice + 1;
}
X
f nix/a/d.nix <<'X'
{ dup = x: x; }
X
f nix/b/d.nix <<'X'
{ dup = x: x; }
X

# ---- Standard ML (no privacy between files: local hides only inside a structure) ----
f sml/u.sml <<'X'
structure U = struct
  fun twice x = x * 2

  fun outer x =
    let fun inner y = y
    in inner x end

  fun secret x = x
end
X
f sml/main.sml <<'X'
fun area n = U.twice n + inner n + dup n

fun shadow twice = twice + 1
X
f sml/a/d.sml <<'X'
fun dup x = x
X
f sml/b/d.sml <<'X'
fun dup x = x
X

# ---- WebAssembly text: modules link through the host, by export names, so
# there is no import between files to follow; a call inside a module is ----
f wat/m.wat <<'X'
(module
  (func $twice (export "twice") (param $x i32) (result i32)
    (i32.mul (local.get $x) (i32.const 2)))
  (func $area (param $n i32) (result i32)
    (call $twice (local.get $n)))
  (func $shadow (param $twice i32) (result i32)
    (local.get $twice)))
X

"$lopan" scan "$m" --refs > "$t/m.idx"
i=$t/m.idx

# lang  main  util  private?  twice  outer  area  shadow  secret  dup
lang() {
    L=$1 main=$2 util=$3 priv=$4 tw=$5 ou=$6 ar=$7 sh=$8 se=$9; shift 9; du=$1
    n="[^\\t]*"; d="(${n}\\.)?"
    check "$L: a call through an import is found" \
        "has \$i '^e\\t(call|use)\\t$main#$d$ar\\t$util#$d$tw\\t'"
    check "$L: a name defined inside a function stays there" \
        "! has \$i '^e\\t$n\\t$main#$n\\t$util#$d$ou(\\.$n)?\\t'"
    check "$L: a parameter hides a definition of the same name" \
        "! has \$i '^e\\t$n\\t$main#$d$sh\\t'"
    [ "$priv" = 1 ] && check "$L: a private definition is not seen from another file" \
        "! has \$i '^e\\t$n\\t$main#$n\\t$util#$d$se\\t'"
    check "$L: two definitions of one name and neither imported: no match, or a guess" \
        "! has \$i '^r\\t$n\\t$main#$n\\t\\d+\\t\\d+\\t$du\\t[^\\t]+\$'"
}

lang c      c/main.c          c/u.c              1  twice outer area shadow secret dup
lang cpp    cpp/main.cpp      cpp/u.cpp          1  twice outer area shadow secret dup
lang js     js/main.js        js/u.js            1  twice outer area shadow secret dup
lang ts     ts/main.ts        ts/u.ts            1  twice outer area shadow secret dup
lang python py/main.py        py/u.py            1  twice outer area shadow _secret dup
lang go     go/main.go        go/util/util.go    1  Twice Outer area shadow secret Dup
lang java   java/app/Main.java java/app/util/U.java 1 twice outer area shadow secret dup
lang kotlin kt/Main.kt        kt/util/U.kt       1  twice outer area shadow secret dup
lang csharp cs/Main.cs        cs/Util/U.cs       1  Twice Outer Area Shadow Secret Dup
lang rust   rs/main.rs        rs/u.rs            1  twice outer area shadow secret dup
lang ruby   rb/main.rb        rb/u.rb            0  twice outer area shadow secret dup
lang lua    lua/main.lua      lua/u.lua          1  twice outer area shadow secret dup
lang zig    zig/main.zig      zig/u.zig          1  twice outer area shadow secret dup
lang ocaml  ml/main.ml        ml/u.ml            1  twice outer area shadow secret dup
lang haskell hs/Main.hs       hs/U.hs            1  twice outer area shadow secret dup
lang scheme scm/main.scm      scm/u.scm          0  twice outer area shadow secret dup
lang racket rkt/main.rkt      rkt/u.rkt          1  twice outer area shadow secret dup
lang lisp   lisp/main.lisp    lisp/u.lisp        0  twice outer area shadow secret dup
lang clojure clj/app/main.clj clj/app/u.clj      1  twice outer area shadow secret dup
lang elixir ex/main.ex        ex/u.ex            1  twice outer area shadow secret dup
lang php    php/main.php      php/u.php          0  twice outer area shadow secret dup
lang scala  scala/Main.scala  scala/util/U.scala 1  twice outer area shadow secret dup
lang swift  swift/main.swift  swift/U.swift      1  twice outer area shadow secret dup
lang shell  sh/main.sh        sh/u.sh            0  twice outer area shadow secret dup
lang lean   lean/Main.lean    lean/Lib/U.lean    1  twice outer area shadow secret dup
lang rocq   rocq/Main.v       rocq/U.v           1  twice outer area shadow secret dup
lang agda   agda/Main.agda    agda/U.agda        1  twice outer area shadow secret dup
lang nix    nix/main.nix      nix/u.nix          0  twice outer area shadow secret dup
lang sml    sml/main.sml      sml/u.sml          0  twice outer area shadow secret dup
check "wat: a call inside a module is found" 'has "$i" "^e\tcall\twat/m.wat#\\\$area\twat/m.wat#\\\$twice\t"'
check "wat: a parameter hides a function of the same name" '! has "$i" "^e\t[^\t]*\twat/m.wat#\\\$shadow\t"'
check "wat: what the module exports is public, the rest private" 'has "$i" "^a\twat/m.wat#\\\$area\tscope\tfile$" && ! has "$i" "^a\twat/m.wat#\\\$twice\tscope\t"'

# interfaces: in every language, a function's prototype ends before its body
"$lopan" scan --grain interface "$m" > "$t/mi.idx" 2>/dev/null
bad=$(python3 - "$t/mi.idx" "$m" <<'PY'
import sys
idx = open(sys.argv[1]).read().split('\n'); root = sys.argv[2]
nodes, sig = {}, {}
for l in idx:
    f = l.split('\t')
    if f[0] == 'n' and len(f) > 7: nodes[f[1]] = int(f[5])
    if f[0] == 'a' and len(f) > 3 and f[2] == 'sig': sig[f[1]] = [int(x) for x in f[3].split()]
langs = set()
for k, (n, cl, cb) in sig.items():
    l0 = nodes[k]; path = k.split('#')[0]
    lines = open(root + '/' + path).read().split('\n')
    langs.add(path.split('/')[0])
    # the line the body opens on, as cut; else the head's last line (unless that is a docstring)
    t = (lines[l0 + cl - 2][:cb] if cl else lines[l0 + n - 2]).rstrip()
    if not cl and t.lstrip()[:3] in ('"""', "'''"): continue
    if t.endswith(('{', ':=', ' do', '=')) or (t.endswith(':') and not t.endswith('::')):
        print(k + ': ' + t.strip())
if len(langs) < 20: print('only %d languages have heads' % len(langs))
PY
)
check "interfaces: every language's prototypes end before the body${bad:+ (got: $bad)}" '[ -z "$bad" ]'

[ "$fails" = 0 ] && echo "matching: all passed" || { echo "matching: $fails failed"; exit 1; }
