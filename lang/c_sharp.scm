; C# for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(class_declaration name: (identifier) @name) @def.class
(struct_declaration name: (identifier) @name) @def.struct
(record_declaration name: (identifier) @name) @def.class
(interface_declaration name: (identifier) @name) @def.interface
(enum_declaration name: (identifier) @name) @def.enum
(delegate_declaration name: (identifier) @name) @def.type
(method_declaration name: (identifier) @name) @def.method
(constructor_declaration name: (identifier) @name) @def.method
(property_declaration name: (identifier) @name) @def.var
(method_declaration) @member
(property_declaration) @member
(enum_member_declaration name: (identifier) @alias)

; ---- mentions ----

(invocation_expression function: (identifier) @ref.call.member)
(invocation_expression function: (member_access_expression expression: (identifier) @object name: (identifier) @ref.call.member))
(invocation_expression function: (member_access_expression name: (identifier) @ref.call.member))
(object_creation_expression type: (identifier) @ref.call)
(member_access_expression name: (identifier) @ref.use.member)
(identifier) @ref.use

; ---- names that stay inside a method ----

(parameter name: (identifier) @local)
(variable_declaration (variable_declarator name: (identifier) @local))
(foreach_statement left: (identifier) @local)
(catch_declaration name: (identifier) @local)
(lambda_expression parameters: (implicit_parameter) @local)

(lambda_expression) @scope

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(string_literal) @paint.string
(verbatim_string_literal) @paint.string
(interpolated_string_expression) @paint.string
(character_literal) @paint.string
(integer_literal) @paint.number
(real_literal) @paint.number
(boolean_literal) @paint.number
(null_literal) @paint.number
(predefined_type) @paint.type
"class" @paint.keyword
"struct" @paint.keyword
"interface" @paint.keyword
"enum" @paint.keyword
"namespace" @paint.keyword
"using" @paint.keyword
"new" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"foreach" @paint.keyword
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
"public" @paint.keyword
"private" @paint.keyword
"protected" @paint.keyword
"internal" @paint.keyword
"static" @paint.keyword
"readonly" @paint.keyword
"const" @paint.keyword
"virtual" @paint.keyword
"override" @paint.keyword
"abstract" @paint.keyword
"sealed" @paint.keyword
"async" @paint.keyword
"await" @paint.keyword
"var" @paint.keyword
"in" @paint.keyword
"is" @paint.keyword
"as" @paint.keyword
"out" @paint.keyword
"ref" @paint.keyword
"this" @paint.keyword
"base" @paint.keyword

; privacy
(method_declaration (modifier) @_m (#eq? @_m "private")) @private
(field_declaration (modifier) @_m (#eq? @_m "private")) @private
(property_declaration (modifier) @_m (#eq? @_m "private")) @private
(class_declaration (modifier) @_m (#eq? @_m "private")) @private
