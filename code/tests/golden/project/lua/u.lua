local M = {}

function M.twice(x) return x * 2 end

function M.outer(x)
  local function inner(y) return y end
  return inner(x)
end

local function secret(x) return x end

return M
