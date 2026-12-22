def twice(x)
  x * 2
end

def outer(x)
  inner = ->(y) { y }
  inner.call(x)
end
