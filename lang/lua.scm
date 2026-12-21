; Lua for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(function_declaration name: (identifier) @name) @def.fn
(function_declaration name: (dot_index_expression field: (identifier) @name)) @def.fn
(function_declaration name: (method_index_expression method: (identifier) @name)) @def.method
(function_declaration name: (method_index_expression)) @member
(function_declaration name: (dot_index_expression)) @member
(chunk (variable_declaration (assignment_statement (variable_list name: (identifier) @name))) @def.var)
(chunk (assignment_statement (variable_list name: (identifier) @name)) @def.var)

; ---- mentions ----

(function_call name: (identifier) @ref.call)
(function_call name: (dot_index_expression table: (identifier) @object field: (identifier) @ref.call.member))
(function_call name: (dot_index_expression field: (identifier) @ref.call))
(function_call name: (method_index_expression method: (identifier) @ref.call.member))
(identifier) @ref.use

; local m = require("a.b"): the names of a/b.lua are reached as m.name
(variable_declaration (assignment_statement
  (variable_list name: (identifier) @import.alias)
  (expression_list value: (function_call name: (identifier) @_r (#eq? @_r "require")
    arguments: (arguments (string content: (string_content) @import.module))))))
(function_call name: (identifier) @_r (#eq? @_r "require")
  arguments: (arguments (string content: (string_content) @import.module)))

; ---- names that stay inside a function ----

(parameters name: (identifier) @local)
(block (variable_declaration (assignment_statement (variable_list name: (identifier) @local))))
(block (variable_declaration (variable_list name: (identifier) @local)))
(for_numeric_clause name: (identifier) @local)
(for_generic_clause (variable_list name: (identifier) @local))

(function_definition) @scope

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(string) @paint.string
(number) @paint.number
[(true) (false) (nil)] @paint.number
"function" @paint.keyword
"local" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"then" @paint.keyword
"else" @paint.keyword
"elseif" @paint.keyword
"end" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"do" @paint.keyword
"repeat" @paint.keyword
"until" @paint.keyword
"in" @paint.keyword
"and" @paint.keyword
"or" @paint.keyword
"not" @paint.keyword
"break" @paint.keyword
"goto" @paint.keyword

; the standard libraries: table.insert is never the project's insert
(function_call name: (dot_index_expression
  table: (identifier) @_std (#any-of? @_std "string" "table" "math" "os" "io" "coroutine" "debug" "utf8")
  field: (identifier) @skip))

; privacy: a local function is its file's own
(_ local_declaration: (function_declaration) @private)
