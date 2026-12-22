package app.util

fun twice(x: Int): Int = x * 2

fun outer(x: Int): Int {
    fun inner(y: Int): Int = y
    return inner(x)
}

private fun secret(x: Int): Int = x
