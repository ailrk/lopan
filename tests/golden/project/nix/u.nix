{
  twice = x: x * 2;
  outer = x:
    let inner = 3;
    in x + inner;
}
