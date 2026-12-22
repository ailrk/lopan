let twice x = x * 2

let outer x =
  let inner y = y in
  inner x

let secret x = x
