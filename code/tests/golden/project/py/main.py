from u import twice


def area(n):
    return twice(n) + inner(n) + _secret(n) + dup(n)


def shadow(twice):
    return twice + 1
