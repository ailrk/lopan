pub fn twice(x: i32) i32 {
    return x * 2;
}

pub fn outer(x: i32) i32 {
    const inner = 3;
    return x + inner;
}

fn secret(x: i32) i32 {
    return x;
}
