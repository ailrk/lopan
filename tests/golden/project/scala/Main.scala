package app

import app.util.U

object Main {
  def area(n: Int): Int = U.twice(n) + inner(n) + U.secret(n) + dup(n)
  def shadow(twice: Int): Int = twice + 1
}
