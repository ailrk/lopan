; Haskell for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----
; a signature and the clauses under it have one name and sit together:
; lopan joins them into one node

(declarations (signature name: (variable) @name) @def.fn)
(declarations (function  name: (variable) @name) @def.fn)
(declarations (bind      name: (variable) @name) @def.fn)
(declarations (signature name: (prefix_id) @name) @def.fn)
(declarations (function (infix operator: (operator) @name)) @def.fn)

(data_type    name: (name) @name) @def.data
(newtype      name: (name) @name) @def.data
(type_synomym name: (name) @name) @def.type   ; as older grammars spell it
(type_synonym name: (name) @name) @def.type
(type_family  name: (name) @name) @def.type
(class        name: (name) @name) @def.class
(instance name: (_) @label patterns: (_)? @label) @def.instance
(foreign_import signature: (signature name: (variable) @name)) @def.fn

; constructors, fields and class methods lead to their type or class
(data_constructor (prefix name: (constructor) @alias))
(data_constructor (record name: (constructor) @alias))
(data_constructor (infix operator: (_) @alias))
(newtype_constructor name: (constructor) @alias)
(gadt_constructor name: (constructor) @alias)
(field_name (variable) @alias)
(class_declarations (signature name: (variable) @alias))

; ---- mentions ----

; M.name: a name from the module imported as M, and from nowhere else
(qualified module: (module) @object id: (variable) @ref.use)
(qualified module: (module) @object id: (name) @ref.use)
(qualified module: (module) @object id: (constructor) @ref.use)
(apply function: (variable) @ref.call)
(variable) @ref.use
(constructor) @ref.use
(name) @ref.use

(import module: (module) @import.module)
(import module: (module) @import.module alias: (module) @import.alias)
(import "qualified") @qualified
; `module X` in the export list: what X stands for is passed on to whoever imports this
(module_export module: (module) @export.name)

; ---- names that stay inside a function ----

(patterns (variable) @local)
(patterns (_ (variable) @local))
(patterns (_ (_ (variable) @local)))
(patterns (_ (_ (_ (variable) @local))))
(local_binds (function name: (variable) @local))
(local_binds (bind name: (variable) @local))
(local_binds (signature name: (variable) @local))
(local_binds (bind pattern: (_ (variable) @local)))
(statement (bind name: (variable) @local))
(bind pattern: (variable) @local)
(bind pattern: (_ (variable) @local))
(bind pattern: (_ (_ (variable) @local)))
(lambda (patterns (variable) @local))
(alternative pattern: (variable) @local)
(alternative pattern: (_ (variable) @local))
(alternative pattern: (_ (_ (variable) @local)))
(type_params (variable) @local)

(comment) @doc
(haddock) @doc

; ---- colours ----

(comment) @paint.comment
(haddock) @paint.comment
(pragma) @paint.comment
(string) @paint.string
(char) @paint.string
(integer) @paint.number
(float) @paint.number
"module" @paint.keyword
"where" @paint.keyword
"import" @paint.keyword
"qualified" @paint.keyword
"as" @paint.keyword
"hiding" @paint.keyword
"data" @paint.keyword
"newtype" @paint.keyword
"type" @paint.keyword
"class" @paint.keyword
"instance" @paint.keyword
"deriving" @paint.keyword
"let" @paint.keyword
"in" @paint.keyword
"do" @paint.keyword
"case" @paint.keyword
"of" @paint.keyword
"if" @paint.keyword
"then" @paint.keyword
"else" @paint.keyword
"forall" @paint.keyword
"infixl" @paint.keyword
"infixr" @paint.keyword
"infix" @paint.keyword
"family" @paint.keyword
"foreign" @paint.keyword

; privacy: a module with an export list keeps the rest to itself
(exports (export variable: (variable) @public.name))
(exports (export type: (name) @public.name))

; the module this file is
(header module: (module) @module.name)
