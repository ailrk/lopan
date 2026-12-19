; OCaml for lopan-ts. Capture names are explained in docs/frontends.md.
; A module is a file: Util.limit is `limit` in util.ml, which lopan finds
; because every module name written is also reported as an import.

; ---- definitions ----

(compilation_unit (value_definition (let_binding pattern: (value_name) @name)) @def.fn)
(structure (value_definition (let_binding pattern: (value_name) @name)) @def.fn)
(type_definition (type_binding name: (type_constructor) @name)) @def.type
(module_definition (module_binding (module_name) @name)) @def.namespace
(module_type_definition (module_type_name) @name) @def.interface
(external (value_name) @name) @def.fn
(exception_definition (constructor_declaration (constructor_name) @name)) @def.type
(class_definition (class_binding (class_name) @name)) @def.class
(constructor_declaration (constructor_name) @alias)
(field_declaration (field_name) @alias)

; ---- mentions ----

(application_expression function: (value_path (module_path (module_name) @object) (value_name) @ref.call))
(application_expression function: (value_path (value_name) @ref.call))
(value_path (module_path (module_name) @object) (value_name) @ref.use)
(value_path (value_name) @ref.use)
(constructor_path (module_path (module_name) @object) (constructor_name) @ref.use)
(constructor_path (constructor_name) @ref.use)
(type_constructor_path (extended_module_path (module_name) @object) (type_constructor) @ref.use)
(type_constructor_path (type_constructor) @ref.use)

; open M: its names are used bare.  M.x anywhere: the file m.ml, by that name
(open_module module: (module_path (module_name) @import.path))
(value_path (module_path (module_name) @import.path @import.alias)) @qualified
(constructor_path (module_path (module_name) @import.path @import.alias)) @qualified
(type_constructor_path (extended_module_path (module_name) @import.path @import.alias)) @qualified

; ---- names that stay inside a function ----

(value_pattern) @local
(let_expression (value_definition (let_binding pattern: (value_name) @local)))

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(string) @paint.string
(character) @paint.string
(number) @paint.number
(boolean) @paint.number
"let" @paint.keyword
"rec" @paint.keyword
"in" @paint.keyword
"and" @paint.keyword
"fun" @paint.keyword
"function" @paint.keyword
"match" @paint.keyword
"with" @paint.keyword
"type" @paint.keyword
"of" @paint.keyword
"module" @paint.keyword
"struct" @paint.keyword
"sig" @paint.keyword
"end" @paint.keyword
"open" @paint.keyword
"if" @paint.keyword
"then" @paint.keyword
"else" @paint.keyword
"begin" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"do" @paint.keyword
"done" @paint.keyword
"try" @paint.keyword
"exception" @paint.keyword
"external" @paint.keyword
"val" @paint.keyword
"mutable" @paint.keyword
"when" @paint.keyword
"as" @paint.keyword
