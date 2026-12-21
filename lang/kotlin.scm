; Kotlin for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(class_declaration name: (identifier) @name) @def.class
(object_declaration name: (identifier) @name) @def.class
(function_declaration name: (identifier) @name) @def.fn
(type_alias type: (identifier) @name) @def.type
(source_file (property_declaration (variable_declaration (identifier) @name)) @def.var)
(class_body (function_declaration) @member)
(enum_entry (identifier) @alias)
; older grammars
(class_declaration (type_identifier) @name) @def.class
(object_declaration (type_identifier) @name) @def.class
(function_declaration (simple_identifier) @name) @def.fn
(enum_entry (simple_identifier) @alias)

; ---- mentions ----

(call_expression (identifier) @ref.call)
(call_expression (navigation_expression (identifier) @object (identifier) @ref.call.member))
(call_expression (navigation_expression (identifier) @ref.call.member .))
(user_type (identifier) @ref.use)
(identifier) @ref.use
(call_expression (simple_identifier) @ref.call)
(call_expression (navigation_expression (navigation_suffix (simple_identifier) @ref.call.member)))
(type_identifier) @ref.use
(simple_identifier) @ref.use

(import (qualified_identifier) @import.module)
(import_header (identifier) @import.module)

; ---- names that stay inside a function ----

(parameter (identifier) @local)
(parameter (simple_identifier) @local)
(function_body (block (property_declaration (variable_declaration (identifier) @local))))
(statements (property_declaration (variable_declaration (simple_identifier) @local)))
(lambda_parameters (variable_declaration (identifier) @local))
(for_statement (variable_declaration (identifier) @local))

(lambda_literal) @scope

(line_comment) @doc
(block_comment) @doc
(multiline_comment) @doc

; ---- colours ----

(line_comment) @paint.comment
(block_comment) @paint.comment
(multiline_comment) @paint.comment
(string_literal) @paint.string
(character_literal) @paint.string
(number_literal) @paint.number
(integer_literal) @paint.number
(real_literal) @paint.number
(boolean_literal) @paint.number
"fun" @paint.keyword
"val" @paint.keyword
"var" @paint.keyword
"class" @paint.keyword
"object" @paint.keyword
"interface" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"do" @paint.keyword
"when" @paint.keyword
"in" @paint.keyword
"is" @paint.keyword
"as" @paint.keyword
"try" @paint.keyword
"catch" @paint.keyword
"finally" @paint.keyword
"throw" @paint.keyword
"import" @paint.keyword
"package" @paint.keyword
"override" @paint.keyword
"private" @paint.keyword
"public" @paint.keyword
"protected" @paint.keyword
"internal" @paint.keyword
"open" @paint.keyword
"abstract" @paint.keyword
"data" @paint.keyword
"sealed" @paint.keyword
"companion" @paint.keyword
"null" @paint.keyword
"this" @paint.keyword
"super" @paint.keyword

; privacy
(function_declaration (modifiers (visibility_modifier) @_v (#eq? @_v "private"))) @private
(class_declaration (modifiers (visibility_modifier) @_v (#eq? @_v "private"))) @private
(property_declaration (modifiers (visibility_modifier) @_v (#eq? @_v "private"))) @private
(object_declaration (modifiers (visibility_modifier) @_v (#eq? @_v "private"))) @private

; the package this file is in: what `import app.util.twice` names
(package_header (identifier) @module.name)
