; JavaScript for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(function_declaration           name: (identifier) @name) @def.fn
(generator_function_declaration name: (identifier) @name) @def.fn
(class_declaration              name: (identifier) @name) @def.class
(method_definition              name: (property_identifier) @name) @def.method
(method_definition              name: (private_property_identifier) @name) @def.method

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

; x.name(): a member, so only a method can be meant; unless x stands for
; another file (import * as x, const x = require(...)), when name is that
; file's
(call_expression function: (member_expression object: (identifier) @object property: (property_identifier) @ref.call.member))
(call_expression function: (member_expression property: (property_identifier) @ref.call.member))
(import_clause (namespace_import (identifier) @namespace))
(import_clause (identifier) @namespace)
(variable_declarator name: (identifier) @namespace
  value: (call_expression function: (identifier) @_r (#eq? @_r "require")))
(new_expression constructor: (identifier) @ref.call)
(identifier) @ref.use

(import_statement source: (string) @import.path)
(export_statement source: (string) @import.path)
(call_expression
  function: (identifier) @_f (#eq? @_f "require")
  arguments: (arguments . (string) @import.path))
(call_expression
  function: (import)
  arguments: (arguments . (string) @import.path))

; ---- names that stay inside a function ----

(formal_parameters (identifier) @local)
(formal_parameters (assignment_pattern left: (identifier) @local))
(formal_parameters (rest_pattern (identifier) @local))
(formal_parameters (object_pattern (shorthand_property_identifier_pattern) @local))
(arrow_function parameter: (identifier) @local)
(statement_block (lexical_declaration  (variable_declarator name: (identifier) @local)))
(statement_block (variable_declaration (variable_declarator name: (identifier) @local)))
(for_statement    initializer: (lexical_declaration (variable_declarator name: (identifier) @local)))
(for_in_statement left: (identifier) @local)
(catch_clause parameter: (identifier) @local)

(arrow_function) @scope
(function_expression) @scope

(comment) @doc
