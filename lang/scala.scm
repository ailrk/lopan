; Scala for lopan-ts. Capture names are explained in docs/frontends.md.

(function_definition name: (identifier) @name) @def.fn
(function_declaration name: (identifier) @name) @def.fn
(class_definition name: (identifier) @name) @def.class
(object_definition name: (identifier) @name) @def.class
(trait_definition name: (identifier) @name) @def.interface
(enum_definition name: (identifier) @name) @def.enum
(type_definition name: (type_identifier) @name) @def.type
(template_body (val_definition pattern: (identifier) @name) @def.var)
(template_body (function_definition) @member)
(template_body (function_declaration) @member)

(call_expression function: (identifier) @ref.call)
(call_expression function: (field_expression field: (identifier) @ref.call.member))
(instance_expression (type_identifier) @ref.call)
(type_identifier) @ref.use
(identifier) @ref.use

(parameter name: (identifier) @local)
(block (val_definition pattern: (identifier) @local))
(block (var_definition pattern: (identifier) @local))
(lambda_expression parameters: (identifier) @local)
(binding name: (identifier) @local)
(case_clause pattern: (identifier) @local)

(lambda_expression) @scope

(comment) @doc
(block_comment) @doc

(comment) @paint.comment
(block_comment) @paint.comment
(string) @paint.string
(interpolated_string_expression) @paint.string
(character_literal) @paint.string
(integer_literal) @paint.number
(floating_point_literal) @paint.number
(boolean_literal) @paint.number
"def" @paint.keyword
"val" @paint.keyword
"var" @paint.keyword
"class" @paint.keyword
"object" @paint.keyword
"trait" @paint.keyword
"extends" @paint.keyword
"with" @paint.keyword
"new" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"do" @paint.keyword
"match" @paint.keyword
"case" @paint.keyword
"try" @paint.keyword
"catch" @paint.keyword
"finally" @paint.keyword
"throw" @paint.keyword
"import" @paint.keyword
"package" @paint.keyword
"private" @paint.keyword
"protected" @paint.keyword
"override" @paint.keyword
"abstract" @paint.keyword
"final" @paint.keyword
"sealed" @paint.keyword
"implicit" @paint.keyword
"lazy" @paint.keyword
"type" @paint.keyword
"enum" @paint.keyword
"given" @paint.keyword
"using" @paint.keyword
"yield" @paint.keyword

; privacy
(function_definition (modifiers (access_modifier) @_a (#match? @_a "^private"))) @private
(val_definition (modifiers (access_modifier) @_a (#match? @_a "^private"))) @private
(class_definition (modifiers (access_modifier) @_a (#match? @_a "^private"))) @private
(object_definition (modifiers (access_modifier) @_a (#match? @_a "^private"))) @private

; the package this file is in
(package_clause name: (package_identifier) @module.name)
