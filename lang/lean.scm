; Lean 4 for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(declaration (def name: (identifier) @name)) @def.fn
(declaration (abbrev name: (identifier) @name)) @def.fn
(declaration (theorem name: (identifier) @name)) @def.theorem
(declaration (axiom name: (identifier) @name)) @def.theorem
(declaration (structure name: (identifier) @name)) @def.struct
(declaration (inductive name: (identifier) @name)) @def.data
(declaration (class_inductive name: (identifier) @name)) @def.class
(declaration (instance name: (identifier) @name)) @def.instance
(declaration (instance !name type: (_) @label)) @def.instance
(declaration (opaque name: (identifier) @name)) @def.fn
(declaration (example)) @def.theorem
(constructor name: (identifier) @alias)
(field name: (identifier) @alias)

; ---- mentions ----

(apply name: (identifier) @ref.call)
(identifier) @ref.use

; an import brings with it what the imported file imports
(import module: (identifier) @export.module)

; ---- names that stay inside a definition ----

(explicit_binder name: (identifier) @local)
(implicit_binder name: (identifier) @local)
(instance_binder name: (identifier) @local)
(fun (parameters (identifier) @local))
(let name: (identifier) @local)

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(string) @paint.string
(char) @paint.string
(number) @paint.number
(float) @paint.number
"def" @paint.keyword
"theorem" @paint.keyword
"lemma" @paint.keyword
"structure" @paint.keyword
"inductive" @paint.keyword
"class" @paint.keyword
"instance" @paint.keyword
"abbrev" @paint.keyword
"axiom" @paint.keyword
"example" @paint.keyword
"where" @paint.keyword
"import" @paint.keyword
"open" @paint.keyword
"namespace" @paint.keyword
"end" @paint.keyword
"section" @paint.keyword
"variable" @paint.keyword
"universe" @paint.keyword
"by" @paint.keyword
"fun" @paint.keyword
"let" @paint.keyword
"have" @paint.keyword
"show" @paint.keyword
"match" @paint.keyword
"with" @paint.keyword
"if" @paint.keyword
"then" @paint.keyword
"else" @paint.keyword
"do" @paint.keyword
"return" @paint.keyword
"at" @paint.keyword
"in" @paint.keyword
"deriving" @paint.keyword
"extends" @paint.keyword
"mutual" @paint.keyword
"private" @paint.keyword
"protected" @paint.keyword
"noncomputable" @paint.keyword

; privacy
(declaration "private") @private
(declaration (modifiers "private")) @private
