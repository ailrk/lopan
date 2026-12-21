; Zig for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(function_declaration name: (identifier) @name) @def.fn
(source_file (variable_declaration (identifier) @name (struct_declaration)) @def.struct)
(source_file (variable_declaration (identifier) @name (enum_declaration)) @def.enum)
(source_file (variable_declaration (identifier) @name (union_declaration)) @def.struct)
(source_file (variable_declaration (identifier) @name) @def.var)
(test_declaration (string) @label) @def.test

; ---- mentions ----

(call_expression function: (identifier) @ref.call)
(call_expression function: (field_expression object: (identifier) @object member: (identifier) @ref.call))
(call_expression function: (field_expression member: (identifier) @ref.call))
(identifier) @ref.use

; const m = @import("x.zig"): the names of x.zig are reached as m.name
(variable_declaration (identifier) @import.alias
  (builtin_function (builtin_identifier) @_b (#eq? @_b "@import") (arguments (string (string_content) @import.path))))

; ---- names that stay inside a function ----

(parameter name: (identifier) @local)
(block (variable_declaration (identifier) @local))
(payload (identifier) @local)

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(string) @paint.string
(multiline_string) @paint.string
(character) @paint.string
(integer) @paint.number
(float) @paint.number
(boolean) @paint.number
(builtin_type) @paint.type
"fn" @paint.keyword
"const" @paint.keyword
"var" @paint.keyword
"pub" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"switch" @paint.keyword
"break" @paint.keyword
"continue" @paint.keyword
"defer" @paint.keyword
"errdefer" @paint.keyword
"try" @paint.keyword
"catch" @paint.keyword
"struct" @paint.keyword
"enum" @paint.keyword
"union" @paint.keyword
"comptime" @paint.keyword
"inline" @paint.keyword
"test" @paint.keyword
"and" @paint.keyword
"or" @paint.keyword
"orelse" @paint.keyword

; privacy: what is pub is seen from other files; a file that has some keeps the rest
(function_declaration "pub") @public
(variable_declaration "pub") @public
