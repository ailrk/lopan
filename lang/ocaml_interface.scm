; OCaml interfaces (.mli) for lopan-ts.

(value_specification (value_name) @name) @def.fn
(type_definition (type_binding name: (type_constructor) @name)) @def.type
(module_definition (module_binding (module_name) @name)) @def.namespace
(module_type_definition (module_type_name) @name) @def.interface
(external (value_name) @name) @def.fn
(exception_definition (constructor_declaration (constructor_name) @name)) @def.type
(constructor_declaration (constructor_name) @alias)
(field_declaration (field_name) @alias)

(type_constructor_path (extended_module_path (module_name) @object) (type_constructor) @ref.use)
(type_constructor_path (type_constructor) @ref.use)
(open_module module: (module_path (module_name) @import.path))
(type_constructor_path (extended_module_path (module_name) @import.path @import.alias)) @qualified

(comment) @doc
(comment) @paint.comment
(string) @paint.string
"val" @paint.keyword
"type" @paint.keyword
"of" @paint.keyword
"module" @paint.keyword
"sig" @paint.keyword
"end" @paint.keyword
"open" @paint.keyword
"exception" @paint.keyword
"external" @paint.keyword
"mutable" @paint.keyword
