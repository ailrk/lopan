require_relative 'u'

def area(n)
  twice(n) + inner(n) + dup(n)
end

def shadow(twice)
  twice + 1
end
