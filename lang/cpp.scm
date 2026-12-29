; C++ for lopan-ts (c.scm plus classes, namespaces and methods). Capture names are explained in docs/frontends.md.

; ---- definitions ----

(function_definition
  declarator: (function_declarator declarator: (identifier) @name)) @def.fn
(function_definition
  declarator: (pointer_declarator
    declarator: (function_declarator declarator: (identifier) @name))) @def.fn
(function_definition
  declarator: (pointer_declarator (pointer_declarator
    declarator: (function_declarator declarator: (identifier) @name)))) @def.fn

(type_definition
  type: (struct_specifier body: (_))
  declarator: (type_identifier) @name) @def.struct
(type_definition
  type: (union_specifier body: (_))
  declarator: (type_identifier) @name) @def.union
(type_definition
  type: (enum_specifier body: (_))
  declarator: (type_identifier) @name) @def.enum
(type_definition declarator: (type_identifier) @name) @def.type
(type_definition
  declarator: (function_declarator
    declarator: (parenthesized_declarator (pointer_declarator declarator: (type_identifier) @name)))) @def.type

(struct_specifier name: (type_identifier) @name body: (_)) @def.struct
(union_specifier  name: (type_identifier) @name body: (_)) @def.union
(enum_specifier   name: (type_identifier) @name body: (_)) @def.enum
(translation_unit (enum_specifier !name body: (_)) @def.enum)
(preproc_ifdef    (enum_specifier !name body: (_)) @def.enum)

(enumerator name: (identifier) @alias)

(preproc_def          name: (identifier) @name) @def.macro
(preproc_function_def name: (identifier) @name) @def.macro

; variables outside functions
(translation_unit (declaration declarator: (identifier) @name) @def.var)
(translation_unit (declaration declarator: (init_declarator declarator: (identifier) @name)) @def.var)
(translation_unit (declaration declarator: (init_declarator declarator: (pointer_declarator declarator: (identifier) @name))) @def.var)
(translation_unit (declaration declarator: (init_declarator declarator: (array_declarator declarator: (identifier) @name))) @def.var)
(translation_unit (declaration declarator: (pointer_declarator declarator: (identifier) @name)) @def.var)
(translation_unit (declaration declarator: (array_declarator declarator: (identifier) @name)) @def.var)

; `extern int x;` declares, it does not define
(declaration (storage_class_specifier) @_s (#eq? @_s "extern")) @skip

; ---- visible in this file only ----

(function_definition (storage_class_specifier) @_s (#eq? @_s "static")) @private
(declaration         (storage_class_specifier) @_s (#eq? @_s "static")) @private
; the usual macro names for `static`; tree-sitter reads them as the type
(function_definition type: (type_identifier) @_t
  (#any-of? @_t "internal" "local" "local_fn" "function" "static_fn" "INTERNAL")) @private
(declaration type: (type_identifier) @_t
  (#any-of? @_t "internal" "global" "local_persist" "global_variable")) @private

; ---- called from outside the code: at the start, at the end ----

(function_definition (attribute_specifier (argument_list (identifier) @_a))
  (#any-of? @_a "constructor" "destructor")) @entry
(function_definition (attribute_specifier (argument_list (call_expression function: (identifier) @_a)))
  (#any-of? @_a "constructor" "destructor")) @entry

; ---- mentions ----

; a prototype: the header says the function exists; it does not use it
(declaration declarator: (function_declarator declarator: (identifier) @ref.declare))
; and so does a name declared at the top of a file with nothing given to it (extern int x; CmdFn Cmd_Init, Cmd_Add;)
(declaration declarator: (identifier) @ref.declare)
; a type only named here, its body elsewhere (typedef struct PackFile PackFile;)
(type_definition type: (struct_specifier name: (type_identifier) @ref.declare !body) declarator: (type_identifier) @ref.declare)
(type_definition type: (union_specifier name: (type_identifier) @ref.declare !body) declarator: (type_identifier) @ref.declare)
(type_definition type: (enum_specifier name: (type_identifier) @ref.declare !body) declarator: (type_identifier) @ref.declare)
(declaration declarator: (pointer_declarator declarator: (function_declarator declarator: (identifier) @ref.declare)))
(declaration declarator: (pointer_declarator declarator: (pointer_declarator declarator: (function_declarator declarator: (identifier) @ref.declare))))
(call_expression function: (identifier) @ref.call)
(type_identifier) @ref.use
(identifier) @ref.use
(preproc_arg) @scan.use

(preproc_include path: (string_literal) @import.text)

; ---- names that stay inside a function ----

(parameter_declaration declarator: (identifier) @local)
(parameter_declaration declarator: (pointer_declarator declarator: (identifier) @local))
(parameter_declaration declarator: (pointer_declarator (pointer_declarator declarator: (identifier) @local)))
(parameter_declaration declarator: (array_declarator declarator: (identifier) @local))
(compound_statement (declaration declarator: (identifier) @local))
(compound_statement (declaration declarator: (init_declarator declarator: (identifier) @local)))
(compound_statement (declaration declarator: (init_declarator declarator: (pointer_declarator declarator: (identifier) @local))))
(compound_statement (declaration declarator: (init_declarator declarator: (array_declarator declarator: (identifier) @local))))
(compound_statement (declaration declarator: (pointer_declarator declarator: (identifier) @local)))
(compound_statement (declaration declarator: (array_declarator declarator: (identifier) @local)))
(for_statement initializer: (declaration declarator: (init_declarator declarator: (identifier) @local)))
(preproc_params (identifier) @local)

(comment) @doc

; `typedef struct Foo Foo;` announces a type, the body is elsewhere
(type_definition type: (struct_specifier !body)) @skip
(type_definition type: (union_specifier !body)) @skip
(type_definition type: (enum_specifier !body)) @skip

; ---- colours ----

(comment) @paint.comment
(string_literal) @paint.string
(char_literal) @paint.string
(system_lib_string) @paint.string
(number_literal) @paint.number
(primitive_type) @paint.type
(sized_type_specifier) @paint.type
"if" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"do" @paint.keyword
"switch" @paint.keyword
"case" @paint.keyword
"default" @paint.keyword
"return" @paint.keyword
"break" @paint.keyword
"continue" @paint.keyword
"goto" @paint.keyword
"struct" @paint.keyword
"union" @paint.keyword
"enum" @paint.keyword
"typedef" @paint.keyword
"sizeof" @paint.keyword
"static" @paint.keyword
"extern" @paint.keyword
"const" @paint.keyword
"inline" @paint.keyword
"volatile" @paint.keyword
"#include" @paint.keyword
"#define" @paint.keyword
"#if" @paint.keyword
"#ifdef" @paint.keyword
"#ifndef" @paint.keyword
"#else" @paint.keyword
"#elif" @paint.keyword
"#endif" @paint.keyword

; ---- C++ ----

(class_specifier name: (type_identifier) @name body: (_)) @def.class
; (a namespace is not a place of its own: what is in it belongs to the file)
(function_definition declarator: (function_declarator declarator: (field_identifier) @name)) @def.method
(function_definition declarator: (function_declarator declarator: (qualified_identifier name: (identifier) @name))) @def.fn
(function_definition declarator: (function_declarator declarator: (destructor_name) @name)) @def.method
(function_definition declarator: (reference_declarator (function_declarator declarator: (identifier) @name))) @def.fn
(template_declaration (function_definition)) @doc
(alias_declaration name: (type_identifier) @name) @def.type
(field_declaration_list (function_definition) @member)
(function_definition declarator: (function_declarator declarator: (qualified_identifier))) @member

(call_expression function: (field_expression field: (field_identifier) @ref.call.member))
(call_expression function: (qualified_identifier name: (identifier) @ref.call))
(namespace_identifier) @ref.use
(preproc_include path: (system_lib_string) @import.text)

(optional_parameter_declaration declarator: (identifier) @local)
(parameter_declaration declarator: (reference_declarator (identifier) @local))
(lambda_expression) @scope

(raw_string_literal) @paint.string
[(true) (false) (null) (this)] @paint.number
"class" @paint.keyword
"namespace" @paint.keyword
"template" @paint.keyword
"typename" @paint.keyword
"public" @paint.keyword
"private" @paint.keyword
"protected" @paint.keyword
"virtual" @paint.keyword
"override" @paint.keyword
"new" @paint.keyword
"delete" @paint.keyword
"try" @paint.keyword
"catch" @paint.keyword
"throw" @paint.keyword
"using" @paint.keyword
"constexpr" @paint.keyword
"auto" @paint.keyword
"operator" @paint.keyword
"friend" @paint.keyword
"explicit" @paint.keyword
"noexcept" @paint.keyword
"nullptr" @paint.keyword

; ---- called by the language itself, or by a library that knows only the interface ----

(function_definition declarator: (function_declarator declarator: (destructor_name))) @entry
