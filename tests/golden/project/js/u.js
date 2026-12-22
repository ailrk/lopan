export function twice(x) { return x * 2; }
export function outer(x) {
  function inner(y) { return y; }
  return inner(x);
}
function secret(x) { return x; }
