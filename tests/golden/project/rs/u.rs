pub fn twice(x: i32) -> i32 { x * 2 }

pub fn outer(x: i32) -> i32 {
    fn inner(y: i32) -> i32 { y }
    inner(x)
}

fn secret(x: i32) -> i32 { x }
