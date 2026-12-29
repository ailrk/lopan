; Go for lopan-ts. Capture names are explained in docs/frontends.md.
; A package is a directory, and its names are reached as pkg.Name: lopan
; matches such a name to the one definition of it in the project, or in
; the same directory (reach=project in the frontends table).

; ---- definitions ----

(function_declaration name: (identifier) @name) @def.fn
(method_declaration name: (field_identifier) @name) @def.method
(type_declaration (type_spec name: (type_identifier) @name type: (struct_type))) @def.struct
(type_declaration (type_spec name: (type_identifier) @name type: (interface_type))) @def.interface
(type_declaration (type_spec name: (type_identifier) @name)) @def.type
(type_declaration (type_alias name: (type_identifier) @name)) @def.type
(source_file (const_declaration (const_spec name: (identifier) @name)) @def.var)
(source_file (var_declaration (var_spec name: (identifier) @name)) @def.var)
(const_spec name: (identifier) @alias)

; ---- called from outside the code: at the start ----

(function_declaration name: (identifier) @_n (#eq? @_n "init")) @entry

; ---- mentions ----

(call_expression function: (identifier) @ref.call)
(call_expression function: (selector_expression field: (field_identifier) @ref.call))
(type_identifier) @ref.use
(identifier) @ref.use
(selector_expression field: (field_identifier) @ref.use)

(import_spec path: (interpreted_string_literal) @import.path)

; ---- names that stay inside a function ----

(parameter_declaration name: (identifier) @local)
(variadic_parameter_declaration name: (identifier) @local)
(short_var_declaration left: (expression_list (identifier) @local))
(var_declaration (var_spec name: (identifier) @local))
(range_clause left: (expression_list (identifier) @local))
(method_declaration receiver: (parameter_list (parameter_declaration name: (identifier) @local)))

(func_literal) @scope

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(interpreted_string_literal) @paint.string
(raw_string_literal) @paint.string
(rune_literal) @paint.string
(int_literal) @paint.number
(float_literal) @paint.number
[(true) (false) (nil)] @paint.number
"func" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"range" @paint.keyword
"switch" @paint.keyword
"case" @paint.keyword
"default" @paint.keyword
"break" @paint.keyword
"continue" @paint.keyword
"go" @paint.keyword
"defer" @paint.keyword
"select" @paint.keyword
"chan" @paint.keyword
"map" @paint.keyword
"struct" @paint.keyword
"interface" @paint.keyword
"type" @paint.keyword
"var" @paint.keyword
"const" @paint.keyword
"package" @paint.keyword
"import" @paint.keyword
"fallthrough" @paint.keyword
"goto" @paint.keyword

; privacy: a name starting with a small letter is its package's own
(function_declaration name: (identifier) @_n (#match? @_n "^[a-z_]")) @private
(method_declaration name: (field_identifier) @_n (#match? @_n "^[a-z_]")) @private
(type_spec name: (type_identifier) @_n (#match? @_n "^[a-z_]")) @private
