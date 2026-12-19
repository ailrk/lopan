; Nix for lopan-ts. Capture names are explained in docs/frontends.md.
; An attribute is a definition; attribute sets nest as they are written.

(binding attrpath: (attrpath . (identifier) @name)) @def.var
(function_expression universal: (identifier) @local)
(formal name: (identifier) @local)

(apply_expression function: (variable_expression name: (identifier) @ref.call))
(variable_expression name: (identifier) @ref.use)
(select_expression attrpath: (attrpath (identifier) @ref.use))

(apply_expression function: (variable_expression name: (identifier) @_i (#eq? @_i "import")) argument: (path_expression) @import.path)
(apply_expression function: (variable_expression name: (identifier) @_i (#eq? @_i "import")) argument: (parenthesized_expression (path_expression) @import.path))

(comment) @doc

(comment) @paint.comment
(string_expression) @paint.string
(indented_string_expression) @paint.string
(path_expression) @paint.string
(integer_expression) @paint.number
(float_expression) @paint.number
"let" @paint.keyword
"in" @paint.keyword
"with" @paint.keyword
"rec" @paint.keyword
"inherit" @paint.keyword
"if" @paint.keyword
"then" @paint.keyword
"else" @paint.keyword
"assert" @paint.keyword
"or" @paint.keyword
