; Python for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(module (function_definition name: (identifier) @name) @def.fn)
(module (decorated_definition definition: (function_definition name: (identifier) @name)) @def.fn)
(class_definition name: (identifier) @name) @def.class
(decorated_definition definition: (class_definition name: (identifier) @name)) @def.class
(class_definition body: (block (function_definition name: (identifier) @name) @def.method))
(class_definition body: (block (decorated_definition definition: (function_definition name: (identifier) @name)) @def.method))
(class_definition body: (block (function_definition) @member))
(class_definition body: (block (decorated_definition) @member))

; names bound at the top of a module
(module (expression_statement (assignment left: (identifier) @name)) @def.var)

; ---- mentions ----

(call function: (identifier) @ref.call)
; x.name(): a method; unless x is a module this file imports under that name
(call function: (attribute object: (identifier) @object attribute: (identifier) @ref.call.member))
(call function: (attribute attribute: (identifier) @ref.call.member))
; the core library's own method names: on some value of unknown type they
; are almost never the project's method of that name
(call function: (attribute attribute: (identifier) @skip (#any-of? @skip "append" "items" "keys" "values" "join" "split" "strip" "format" "startswith" "endswith" "lower" "upper" "extend" "encode" "decode")))
(attribute object: (identifier) @object attribute: (identifier) @ref.use.member)
(identifier) @ref.use

; import a.b [as m]: the names of a.b are reached as a.b.name or m.name
(import_statement name: (dotted_name) @import.module) @qualified
(import_statement name: (aliased_import name: (dotted_name) @import.module alias: (identifier) @import.alias)) @qualified
; from a.b import x: x is used bare
(import_from_statement module_name: (dotted_name) @import.module)
(import_from_statement module_name: (relative_import) @import.module)

; ---- names that stay inside a function ----

(parameters (identifier) @local)
(parameters (default_parameter name: (identifier) @local))
(parameters (typed_parameter (identifier) @local))
(parameters (typed_default_parameter name: (identifier) @local))
(parameters (list_splat_pattern (identifier) @local))
(parameters (dictionary_splat_pattern (identifier) @local))
(lambda_parameters (identifier) @local)
(assignment left: (identifier) @local)
(assignment left: (pattern_list (identifier) @local))
(named_expression name: (identifier) @local)
(for_statement left: (identifier) @local)
(for_in_clause left: (identifier) @local)
(with_item value: (as_pattern alias: (as_pattern_target (identifier) @local)))
(except_clause (as_pattern alias: (as_pattern_target (identifier) @local)))

(lambda) @scope
(list_comprehension) @scope
(generator_expression) @scope
(dictionary_comprehension) @scope

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(string) @paint.string
(integer) @paint.number
(float) @paint.number
[(true) (false) (none)] @paint.number
"def" @paint.keyword
"class" @paint.keyword
"return" @paint.keyword
"if" @paint.keyword
"elif" @paint.keyword
"else" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"in" @paint.keyword
"not" @paint.keyword
"and" @paint.keyword
"or" @paint.keyword
"is" @paint.keyword
"import" @paint.keyword
"from" @paint.keyword
"as" @paint.keyword
"with" @paint.keyword
"try" @paint.keyword
"except" @paint.keyword
"finally" @paint.keyword
"raise" @paint.keyword
"pass" @paint.keyword
"break" @paint.keyword
"continue" @paint.keyword
"lambda" @paint.keyword
"yield" @paint.keyword
"async" @paint.keyword
"await" @paint.keyword
"global" @paint.keyword
"nonlocal" @paint.keyword
"assert" @paint.keyword
"del" @paint.keyword

; privacy: a name starting with one underscore is the module's own
(function_definition name: (identifier) @_n (#match? @_n "^_[^_]")) @private
(class_definition name: (identifier) @_n (#match? @_n "^_[^_]")) @private
(decorated_definition definition: (function_definition name: (identifier) @_n (#match? @_n "^_[^_]"))) @private

; ---- called by the language itself, or by a library that knows only the interface ----

(function_definition name: (identifier) @_n (#match? @_n "^__.+__$")) @entry
(decorated_definition definition: (function_definition name: (identifier) @_n (#match? @_n "^__.+__$"))) @entry
; a method of a class made from another: that one may call it (do_GET)
(class_definition superclasses: (argument_list (_)) body: (block (function_definition) @entry))
(class_definition superclasses: (argument_list (_)) body: (block (decorated_definition) @entry))
