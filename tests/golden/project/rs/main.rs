mod u;
mod a;
mod b;
use u::twice;

fn area(n: i32) -> i32 { twice(n) + inner(n) + secret(n) + dup(n) }

fn shadow(twice: i32) -> i32 { twice + 1 }

fn main() { area(1); shadow(1); }
