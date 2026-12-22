def twice(x):
    return x * 2


def outer(x):
    def inner(y):
        return y
    return inner(x)


def _secret(x):
    return x
