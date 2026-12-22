structure U = struct
  fun twice x = x * 2

  fun outer x =
    let fun inner y = y
    in inner x end

  fun secret x = x
end
