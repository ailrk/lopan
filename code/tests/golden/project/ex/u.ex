defmodule App.U do
  def twice(x), do: x * 2

  def outer(x) do
    inner = fn y -> y end
    inner.(x)
  end

  defp secret(x), do: x
end
