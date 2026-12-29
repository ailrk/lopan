export function twice(x: number): number { return x * 2; }
export function outer(x: number): number {
  function inner(y: number): number { return y; }
  return inner(x);
}
function secret(x: number): number { return x; }
