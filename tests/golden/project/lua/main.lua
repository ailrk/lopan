local u = require("u")

local function area(n)
  return u.twice(n) + inner(n) + secret(n) + dup(n)
end

local function shadow(twice)
  return twice + 1
end
