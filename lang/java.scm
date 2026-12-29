; Java for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(class_declaration name: (identifier) @name) @def.class
(interface_declaration name: (identifier) @name) @def.interface
(enum_declaration name: (identifier) @name) @def.enum
(record_declaration name: (identifier) @name) @def.class
(annotation_type_declaration name: (identifier) @name) @def.interface
(method_declaration name: (identifier) @name) @def.method
(constructor_declaration name: (identifier) @name) @def.method
(method_declaration) @member
(enum_constant name: (identifier) @alias)

; ---- mentions ----

(method_invocation !object name: (identifier) @ref.call.member)
(method_invocation object: (identifier) @object name: (identifier) @ref.call.member)
(method_invocation name: (identifier) @ref.call.member)
(object_creation_expression type: (type_identifier) @ref.call)
(type_identifier) @ref.use
(identifier) @ref.use

; import a.b.C: the file a/b/C.java
(import_declaration (scoped_identifier) @import.module)

; ---- names that stay inside a method ----

(formal_parameter name: (identifier) @local)
(spread_parameter (variable_declarator name: (identifier) @local))
(local_variable_declaration declarator: (variable_declarator name: (identifier) @local))
(enhanced_for_statement name: (identifier) @local)
(catch_formal_parameter name: (identifier) @local)
(lambda_expression parameters: (identifier) @local)
(inferred_parameters (identifier) @local)
(resource name: (identifier) @local)

(lambda_expression) @scope

(line_comment) @doc
(block_comment) @doc

; ---- colours ----

(line_comment) @paint.comment
(block_comment) @paint.comment
(string_literal) @paint.string
(character_literal) @paint.string
[(decimal_integer_literal) (hex_integer_literal) (decimal_floating_point_literal) (true) (false) (null_literal)] @paint.number
[(integral_type) (floating_point_type) (boolean_type) (void_type)] @paint.type
"class" @paint.keyword
"interface" @paint.keyword
"enum" @paint.keyword
"extends" @paint.keyword
"implements" @paint.keyword
"new" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"do" @paint.keyword
"switch" @paint.keyword
"case" @paint.keyword
"default" @paint.keyword
"break" @paint.keyword
"continue" @paint.keyword
"try" @paint.keyword
"catch" @paint.keyword
"finally" @paint.keyword
"throw" @paint.keyword
"throws" @paint.keyword
"import" @paint.keyword
"package" @paint.keyword
"public" @paint.keyword
"private" @paint.keyword
"protected" @paint.keyword
"static" @paint.keyword
"final" @paint.keyword
"abstract" @paint.keyword
"synchronized" @paint.keyword
"instanceof" @paint.keyword

; privacy
(method_declaration (modifiers "private")) @private
(field_declaration (modifiers "private")) @private
(class_declaration (modifiers "private")) @private
(constructor_declaration (modifiers "private")) @private

; ---- called by the language itself, or by a library that knows only the interface ----

(method_declaration (modifiers (marker_annotation name: (identifier) @_a)) (#any-of? @_a "Override" "Test")) @entry
