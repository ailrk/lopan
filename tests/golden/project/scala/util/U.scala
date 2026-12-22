package app.util

object U {
  def twice(x: Int): Int = x * 2
  def outer(x: Int): Int = {
    def inner(y: Int): Int = y
    inner(x)
  }
  private def secret(x: Int): Int = x
}
