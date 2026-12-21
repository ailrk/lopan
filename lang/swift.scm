; Swift for lopan-ts. Capture names are explained in docs/frontends.md.

(function_declaration name: (simple_identifier) @name) @def.fn
(class_declaration name: (type_identifier) @name) @def.class
(class_declaration name: (user_type (type_identifier) @label)) @def.class
(protocol_declaration name: (type_identifier) @name) @def.interface
(typealias_declaration name: (type_identifier) @name) @def.type
(protocol_function_declaration name: (simple_identifier) @name) @def.fn
(class_body (function_declaration) @member)
(protocol_body (protocol_function_declaration) @member)
(enum_entry name: (simple_identifier) @alias)
(source_file (property_declaration name: (pattern bound_identifier: (simple_identifier) @name)) @def.var)

(call_expression (simple_identifier) @ref.call)
(call_expression (navigation_expression suffix: (navigation_suffix suffix: (simple_identifier) @ref.call.member)))
(type_identifier) @ref.use
(simple_identifier) @ref.use

(parameter name: (simple_identifier) @local)
(statements (property_declaration name: (pattern bound_identifier: (simple_identifier) @local)))
(for_statement item: (pattern bound_identifier: (simple_identifier) @local))
(lambda_parameter (simple_identifier) @local)

(lambda_literal) @scope

(comment) @doc
(multiline_comment) @doc

(comment) @paint.comment
(multiline_comment) @paint.comment
(line_string_literal) @paint.string
(multi_line_string_literal) @paint.string
(integer_literal) @paint.number
(real_literal) @paint.number
(boolean_literal) @paint.number
"func" @paint.keyword
"let" @paint.keyword
"var" @paint.keyword
"class" @paint.keyword
"struct" @paint.keyword
"enum" @paint.keyword
"protocol" @paint.keyword
"extension" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"repeat" @paint.keyword
"switch" @paint.keyword
"case" @paint.keyword
"default" @paint.keyword
"break" @paint.keyword
"continue" @paint.keyword
"guard" @paint.keyword
"defer" @paint.keyword
"do" @paint.keyword
"try" @paint.keyword
"catch" @paint.keyword
"throw" @paint.keyword
"throws" @paint.keyword
"import" @paint.keyword
"public" @paint.keyword
"private" @paint.keyword
"internal" @paint.keyword
"fileprivate" @paint.keyword
"open" @paint.keyword
"static" @paint.keyword
"final" @paint.keyword
"override" @paint.keyword
"init" @paint.keyword
"self" @paint.keyword
"nil" @paint.keyword
"in" @paint.keyword
"where" @paint.keyword
"as" @paint.keyword
"is" @paint.keyword

; privacy
(function_declaration (modifiers (visibility_modifier) @_v (#any-of? @_v "private" "fileprivate"))) @private
(class_declaration (modifiers (visibility_modifier) @_v (#any-of? @_v "private" "fileprivate"))) @private
(property_declaration (modifiers (visibility_modifier) @_v (#any-of? @_v "private" "fileprivate"))) @private
