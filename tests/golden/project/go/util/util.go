package util

func Twice(x int) int { return x * 2 }

func Outer(x int) int {
	const inner = 3
	return x + inner
}

func secret(x int) int { return x }
