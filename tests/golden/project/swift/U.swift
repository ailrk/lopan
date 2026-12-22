func twice(_ x: Int) -> Int { return x * 2 }

func outer(_ x: Int) -> Int {
    func inner(_ y: Int) -> Int { return y }
    return inner(x)
}

private func secret(_ x: Int) -> Int { return x }
