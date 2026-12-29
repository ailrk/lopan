; TypeScript for lopan-ts (javascript.scm plus types). Capture names are explained in docs/frontends.md.

; ---- definitions ----

(function_declaration           name: (identifier) @name) @def.fn
(generator_function_declaration name: (identifier) @name) @def.fn
(method_definition              name: (property_identifier) @name) @def.method

; const f = () => ..., at any depth
(lexical_declaration
  (variable_declarator name: (identifier) @name
    value: [(arrow_function) (function_expression) (generator_function)])) @def.fn
(variable_declaration
  (variable_declarator name: (identifier) @name
    value: [(arrow_function) (function_expression) (generator_function)])) @def.fn
(lexical_declaration
  (variable_declarator name: (identifier) @name value: (class))) @def.class

; other constants and variables of the module
(program (lexical_declaration  (variable_declarator name: (identifier) @name)) @def.var)
(program (variable_declaration (variable_declarator name: (identifier) @name)) @def.var)
(program (export_statement declaration:
  (lexical_declaration (variable_declarator name: (identifier) @name)) @def.var))

; ---- mentions ----

(call_expression function: (identifier) @ref.call)
(method_definition) @member
(abstract_method_signature) @member

; x.name(): a member, so only a method can be meant; unless x stands for
; another file (import * as x, const x = require(...)), when name is looked
; for in that file
(call_expression function: (member_expression object: (identifier) @object property: (property_identifier) @ref.call.member))
(call_expression function: (member_expression property: (property_identifier) @ref.call.member))
; the core library's own method names: on some value of unknown type they
; are almost never the project's method of that name
(call_expression function: (member_expression property: (property_identifier) @skip (#any-of? @skip "map" "filter" "forEach" "reduce" "push" "pop" "shift" "unshift" "slice" "splice" "join" "split" "indexOf" "includes" "some" "every" "then" "catch" "finally" "toString" "call" "apply" "bind" "concat" "trim" "startsWith" "endsWith" "toLowerCase" "toUpperCase" "keys" "values" "entries")))
(member_expression object: (identifier) @object property: (property_identifier) @ref.use.member)
(new_expression constructor: (identifier) @ref.call)
(identifier) @ref.use

(import_statement source: (string) @import.path)
(import_statement (import_clause (namespace_import (identifier) @import.alias)) source: (string) @import.path) @qualified
(import_statement (import_clause (identifier) @import.alias) source: (string) @import.path)
(variable_declarator name: (identifier) @import.alias
  value: (call_expression function: (identifier) @_q (#eq? @_q "require") arguments: (arguments . (string) @import.path)))
; export ... from './x': x is passed on to whoever imports this file
(export_statement source: (string) @export.path)
(call_expression
  function: (identifier) @_f (#eq? @_f "require")
  arguments: (arguments . (string) @import.path))
(call_expression
  function: (import)
  arguments: (arguments . (string) @import.path))

; ---- names that stay inside a function ----

(arrow_function parameter: (identifier) @local)
(statement_block (lexical_declaration  (variable_declarator name: (identifier) @local)))
(statement_block (variable_declaration (variable_declarator name: (identifier) @local)))
(for_statement    initializer: (lexical_declaration (variable_declarator name: (identifier) @local)))
(for_in_statement left: (identifier) @local)
(catch_clause parameter: (identifier) @local)

(arrow_function) @scope
(function_expression) @scope

(comment) @doc

; ---- TypeScript ----

(method_definition name: (private_property_identifier) @name) @def.method
(abstract_class_declaration name: (type_identifier) @name) @def.class
(class_declaration          name: (type_identifier) @name) @def.class
(interface_declaration      name: (type_identifier) @name) @def.interface
(type_alias_declaration     name: (type_identifier) @name) @def.type
(enum_declaration           name: (identifier) @name) @def.enum
(function_signature         name: (identifier) @name) @def.fn
(internal_module            name: (identifier) @name) @def.namespace
(abstract_method_signature  name: (property_identifier) @name) @def.method

(type_identifier) @ref.use

(required_parameter pattern: (identifier) @local)
(optional_parameter pattern: (identifier) @local)
(required_parameter pattern: (object_pattern (shorthand_property_identifier_pattern) @local))
(type_parameter name: (type_identifier) @local)

; ---- colours ----

(comment) @paint.comment
(string) @paint.string
(template_string) @paint.string
(regex) @paint.string
(number) @paint.number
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
"throw" @paint.keyword
"try" @paint.keyword
"catch" @paint.keyword
"finally" @paint.keyword
"function" @paint.keyword
"class" @paint.keyword
"extends" @paint.keyword
"new" @paint.keyword
"const" @paint.keyword
"let" @paint.keyword
"var" @paint.keyword
"import" @paint.keyword
"export" @paint.keyword
"from" @paint.keyword
"as" @paint.keyword
"async" @paint.keyword
"await" @paint.keyword
"yield" @paint.keyword
"typeof" @paint.keyword
"instanceof" @paint.keyword
"in" @paint.keyword
"of" @paint.keyword
"delete" @paint.keyword
"static" @paint.keyword
"get" @paint.keyword
"set" @paint.keyword
[(true) (false) (null) (undefined) (this) (super)] @paint.number
(predefined_type) @paint.type
"interface" @paint.keyword
"type" @paint.keyword
"enum" @paint.keyword
"implements" @paint.keyword
"namespace" @paint.keyword
"declare" @paint.keyword
"readonly" @paint.keyword
"abstract" @paint.keyword
"public" @paint.keyword
"private" @paint.keyword
"protected" @paint.keyword
"keyof" @paint.keyword
"is" @paint.keyword

; privacy: a module that exports something keeps the rest to itself
(export_statement) @public
(export_specifier name: (identifier) @public.name)

; ---- called by the language itself, or by a library that knows only the interface ----

(method_definition name: (property_identifier) @_n (#eq? @_n "constructor")) @entry
; a method of a class made from another: that one may call it (render)
(class_declaration (class_heritage) body: (class_body (method_definition) @entry))
