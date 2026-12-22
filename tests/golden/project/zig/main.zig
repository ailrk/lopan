const u = @import("u.zig");

fn area(n: i32) i32 {
    return u.twice(n) + inner + u.secret(n) + dup(n);
}

fn shadow(twice: i32) i32 {
    return twice + 1;
}
