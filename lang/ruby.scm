; Ruby for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(class name: (constant) @name) @def.class
(class name: (scope_resolution name: (constant) @name)) @def.class
(module name: (constant) @name) @def.namespace
(method name: (_) @name) @def.method
(singleton_method name: (_) @name) @def.method
(method) @member
(singleton_method) @member
(program (assignment left: (constant) @name) @def.var)

; ---- mentions ----

(call receiver: (constant) @object method: (identifier) @ref.call.member)
(call receiver: (_) method: (identifier) @ref.call.member)
; the core library's own method names: on some value of unknown type they
; are almost never the project's method of that name
(call receiver: (_) method: (identifier) @skip (#any-of? @skip "each" "map" "select" "reject" "collect" "inject" "reduce" "detect" "include?" "empty?" "any?" "all?" "none?" "length" "size" "push" "pop" "shift" "unshift" "join" "split" "merge" "merge!" "keys" "values" "key?" "has_key?" "dup" "freeze" "frozen?" "to_s" "to_sym" "to_i" "to_a" "to_h" "to_str" "inspect" "is_a?" "kind_of?" "respond_to?" "nil?" "equal?" "hash" "start_with?" "end_with?" "gsub" "sub" "strip" "downcase" "upcase" "sort" "sort_by" "uniq" "flatten" "compact" "zip" "each_with_index" "each_with_object" "group_by" "map!" "tap" "instance_of?" "instance_variable_get" "instance_variable_set" "concat"))
(call !receiver method: (identifier) @ref.call.member)
(constant) @ref.use
(identifier) @ref.call.member

(call method: (identifier) @_m (#any-of? @_m "require" "require_relative" "load")
  arguments: (argument_list (string (string_content) @import.path)))

; ---- names that stay inside a method ----

(method_parameters (identifier) @local)
(method_parameters (optional_parameter name: (identifier) @local))
(method_parameters (keyword_parameter name: (identifier) @local))
(method_parameters (splat_parameter name: (identifier) @local))
(block_parameters (identifier) @local)
(lambda_parameters (identifier) @local)
(assignment left: (identifier) @local)
(operator_assignment left: (identifier) @local)

(block) @scope
(do_block) @scope
(lambda) @scope

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(string) @paint.string
(simple_symbol) @paint.string
(regex) @paint.string
(integer) @paint.number
(float) @paint.number
[(true) (false) (nil) (self)] @paint.number
"def" @paint.keyword
"end" @paint.keyword
"class" @paint.keyword
"module" @paint.keyword
"if" @paint.keyword
"elsif" @paint.keyword
"else" @paint.keyword
"unless" @paint.keyword
"while" @paint.keyword
"until" @paint.keyword
"for" @paint.keyword
"in" @paint.keyword
"do" @paint.keyword
"return" @paint.keyword
"yield" @paint.keyword
"begin" @paint.keyword
"rescue" @paint.keyword
"ensure" @paint.keyword
"case" @paint.keyword
"when" @paint.keyword
"then" @paint.keyword
"and" @paint.keyword
"or" @paint.keyword
"not" @paint.keyword
"super" @paint.keyword
"alias" @paint.keyword

; ---- called by the language itself, or by a library that knows only the interface ----

(method name: (identifier) @_n (#eq? @_n "initialize")) @entry
