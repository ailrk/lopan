; Rust for lopan-ts. Capture names are explained in docs/frontends.md.
; Functions inside an impl are definitions of the file (the impl block is
; not a place of its own), so Type::new and x.len() both find them by name.

; ---- definitions ----

(function_item name: (identifier) @name) @def.fn
(function_signature_item name: (identifier) @name) @def.fn
(struct_item name: (type_identifier) @name) @def.struct
(enum_item name: (type_identifier) @name) @def.enum
(union_item name: (type_identifier) @name) @def.struct
(trait_item name: (type_identifier) @name) @def.interface
(type_item name: (type_identifier) @name) @def.type
(mod_item name: (identifier) @name body: (_)) @def.namespace
(macro_definition name: (identifier) @name) @def.macro
(source_file (const_item name: (identifier) @name) @def.var)
(source_file (static_item name: (identifier) @name) @def.var)
(enum_variant name: (identifier) @alias)

; ---- called from outside the code: by the test runner, by another language, at the start ----

((attribute_item (attribute (identifier) @_a)) . (function_item) @entry
  (#any-of? @_a "test" "bench" "no_mangle" "ctor" "dtor" "panic_handler"))
; ... with another attribute between them (#[ignore])
((attribute_item (attribute (identifier) @_a)) . (attribute_item) . (function_item) @entry
  (#any-of? @_a "test" "bench" "no_mangle" "ctor" "dtor" "panic_handler"))

; ---- mentions ----

(call_expression function: (identifier) @ref.call)
(call_expression function: (scoped_identifier name: (identifier) @ref.call))
(call_expression function: (field_expression field: (field_identifier) @ref.call))
(macro_invocation macro: (identifier) @ref.call)
(type_identifier) @ref.use
(identifier) @ref.use

; mod x;  is the file x.rs (or x/mod.rs)
(mod_item name: (identifier) @import.path !body)

; ---- names that stay inside a function ----

(parameter pattern: (identifier) @local)
(closure_parameters (identifier) @local)
(let_declaration pattern: (identifier) @local)
(let_declaration pattern: (mut_pattern (identifier) @local))
(let_declaration pattern: (tuple_pattern (identifier) @local))
(for_expression pattern: (identifier) @local)
(match_arm pattern: (match_pattern (identifier) @local))
(tuple_struct_pattern (identifier) @local)

(closure_expression) @scope

(line_comment) @doc
(block_comment) @doc
(attribute_item) @doc

; ---- colours ----

(line_comment) @paint.comment
(block_comment) @paint.comment
(string_literal) @paint.string
(raw_string_literal) @paint.string
(char_literal) @paint.string
[(integer_literal) (float_literal) (boolean_literal)] @paint.number
(primitive_type) @paint.type
"fn" @paint.keyword
"let" @paint.keyword
"mut" @paint.keyword
"pub" @paint.keyword
"struct" @paint.keyword
"enum" @paint.keyword
"impl" @paint.keyword
"trait" @paint.keyword
"type" @paint.keyword
"mod" @paint.keyword
"use" @paint.keyword
"const" @paint.keyword
"static" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"match" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"loop" @paint.keyword
"in" @paint.keyword
"break" @paint.keyword
"continue" @paint.keyword
"as" @paint.keyword
"where" @paint.keyword
"unsafe" @paint.keyword
"async" @paint.keyword
"await" @paint.keyword
"move" @paint.keyword
"ref" @paint.keyword
"dyn" @paint.keyword

; privacy: what is pub is seen from other modules; a file that has some keeps the rest
(_ (visibility_modifier)) @public

; ---- called by the language itself, or by a library that knows only the interface ----

(impl_item trait: (_) body: (declaration_list (function_item) @entry))
