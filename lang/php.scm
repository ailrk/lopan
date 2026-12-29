; PHP for lopan-ts. Capture names are explained in docs/frontends.md.

(function_definition name: (name) @name) @def.fn
(class_declaration name: (name) @name) @def.class
(interface_declaration name: (name) @name) @def.interface
(trait_declaration name: (name) @name) @def.class
(enum_declaration name: (name) @name) @def.enum
(method_declaration name: (name) @name) @def.method
(method_declaration) @member
(const_declaration (const_element (name) @name)) @def.var

(function_call_expression function: (name) @ref.call)
(member_call_expression name: (name) @ref.call.member)
(scoped_call_expression name: (name) @ref.call.member)
(nullsafe_member_call_expression name: (name) @ref.call.member)
(object_creation_expression (name) @ref.call)
(named_type (name) @ref.use)
(name) @ref.use

(require_expression (string (string_content) @import.text))
(require_once_expression (string (string_content) @import.text))
(include_expression (string (string_content) @import.text))
(include_once_expression (string (string_content) @import.text))

(comment) @doc

(comment) @paint.comment
(string) @paint.string
(encapsed_string) @paint.string
(integer) @paint.number
(float) @paint.number
(boolean) @paint.number
(null) @paint.number
(primitive_type) @paint.type
"function" @paint.keyword
"class" @paint.keyword
"interface" @paint.keyword
"trait" @paint.keyword
"extends" @paint.keyword
"implements" @paint.keyword
"new" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"else" @paint.keyword
"elseif" @paint.keyword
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
"static" @paint.keyword
"final" @paint.keyword
"abstract" @paint.keyword
"namespace" @paint.keyword
"use" @paint.keyword
"as" @paint.keyword
"echo" @paint.keyword
"const" @paint.keyword

; parameters are the function's own (a $variable is never a function anyway)
(simple_parameter name: (variable_name (name) @local))
(variadic_parameter name: (variable_name (name) @local))

; ---- called by the language itself, or by a library that knows only the interface ----

(method_declaration name: (name) @_n (#match? @_n "^__")) @entry
