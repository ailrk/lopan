package app

import app.util.twice

fun area(n: Int): Int = twice(n) + inner(n) + secret(n) + dup(n)

fun shadow(twice: Int): Int = twice + 1
