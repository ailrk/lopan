(module
  (func $twice (export "twice") (param $x i32) (result i32)
    (i32.mul (local.get $x) (i32.const 2)))
  (func $area (param $n i32) (result i32)
    (call $twice (local.get $n)))
  (func $shadow (param $twice i32) (result i32)
    (local.get $twice)))
