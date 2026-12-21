; Elixir for lopan-ts. Capture names are explained in docs/frontends.md.
; Definitions are calls to def and its kin.

(call target: (identifier) @_d (#eq? @_d "defmodule") (arguments (alias) @name)) @def.namespace
(call target: (identifier) @_d (#any-of? @_d "defprotocol" "defimpl") (arguments (alias) @name)) @def.interface
(call target: (identifier) @_d (#any-of? @_d "def" "defp" "defmacro" "defmacrop" "defguard" "defdelegate")
  (arguments (call target: (identifier) @name))) @def.fn
(call target: (identifier) @_d (#any-of? @_d "def" "defp" "defmacro" "defmacrop")
  (arguments (identifier) @name)) @def.fn
(call target: (identifier) @_d (#any-of? @_d "def" "defp" "defmacro" "defmacrop" "defguard")
  (arguments (binary_operator left: (call target: (identifier) @name)))) @def.fn

; a function is a member of its module: Mod.fun() finds it from anywhere
(call target: (identifier) @_d (#any-of? @_d "def" "defp" "defmacro" "defmacrop" "defguard" "defdelegate")) @member
; Mod.fun(...): a function of the module of that name
(call target: (dot left: (alias) @object right: (identifier) @ref.call.member))
(call target: (dot left: (identifier) right: (identifier) @ref.call.member))
(call target: (identifier) @ref.call)
(alias) @ref.use

(comment) @doc

(comment) @paint.comment
(string) @paint.string
(charlist) @paint.string
(atom) @paint.type
(integer) @paint.number
(float) @paint.number
(boolean) @paint.number
(nil) @paint.number
(call target: (identifier) @paint.keyword (#any-of? @paint.keyword "def" "defp" "defmodule" "defmacro" "defmacrop" "defstruct" "defprotocol" "defimpl" "defguard" "alias" "import" "require" "use" "if" "unless" "case" "cond" "with" "for" "raise" "try"))
"do" @paint.keyword
"end" @paint.keyword
"fn" @paint.keyword
"when" @paint.keyword
"and" @paint.keyword
"or" @paint.keyword
"not" @paint.keyword
"in" @paint.keyword
"after" @paint.keyword
"rescue" @paint.keyword
"catch" @paint.keyword
"else" @paint.keyword

; privacy: defp is its module's own
((call target: (identifier) @_d) @private (#any-of? @_d "defp" "defmacrop"))

; the module a file defines: what `import App.U` names
(source (call target: (identifier) @_d (#eq? @_d "defmodule") (arguments (alias) @module.name)))

; import, require, use: the module's file, whose functions are then seen by their plain names
(call target: (identifier) @_i (#any-of? @_i "import" "require" "use") (arguments . (alias) @import.module))
