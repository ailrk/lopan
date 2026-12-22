defmodule App.Main do
  import App.U

  def area(n), do: twice(n) + inner(n) + secret(n) + dup(n)

  def shadow(twice), do: twice + 1
end
