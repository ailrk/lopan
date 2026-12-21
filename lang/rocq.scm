; Rocq (Coq) for lopan-ts. Capture names are explained in docs/frontends.md.
; A statement and the proof after it are one place: @open lets a
; definition run on to the next one.

; ---- definitions ----

(sentence (definition_command (ident_decl (ident) @name))) @def.fn
(sentence (fixpoint_command (ident_decl (ident) @name))) @def.fn
(sentence (inductive_command (inductive_definition name: (ident) @name))) @def.data
(sentence (theorem_command (ident_decl (ident) @name))) @def.theorem
(sentence (theorem_command)) @open
(sentence (assumption_command (assumpt (ident_decl (ident) @name)))) @def.theorem
(sentence (ltac_definition name: (ident) @name)) @def.fn
(constructor name: (ident) @alias)

; ---- mentions ----

(application . (ident) @ref.call)
(ident) @ref.use

(require_command (filtered_import module: (dotted_qualid) @import.module))
(require_command (filtered_import module: (ident) @import.module))

; ---- names that stay inside a definition ----

(binder (ident) @local)

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(string) @paint.string
(number) @paint.number
"Definition" @paint.keyword
"Fixpoint" @paint.keyword
"Inductive" @paint.keyword
"Record" @paint.keyword
"Lemma" @paint.keyword
"Theorem" @paint.keyword
"Corollary" @paint.keyword
"Proposition" @paint.keyword
"Fact" @paint.keyword
"Remark" @paint.keyword
"Example" @paint.keyword
"Axiom" @paint.keyword
"Parameter" @paint.keyword
"Hypothesis" @paint.keyword
"Variable" @paint.keyword
"Instance" @paint.keyword
"Class" @paint.keyword
"Proof" @paint.keyword
"Qed" @paint.keyword
"Defined" @paint.keyword
"Admitted" @paint.keyword
"Require" @paint.keyword
"Import" @paint.keyword
"Export" @paint.keyword
"From" @paint.keyword
"Section" @paint.keyword
"End" @paint.keyword
"Module" @paint.keyword
"Notation" @paint.keyword
"Ltac" @paint.keyword
"match" @paint.keyword
"with" @paint.keyword
"end" @paint.keyword
"fun" @paint.keyword
"forall" @paint.keyword
"exists" @paint.keyword
"let" @paint.keyword
"in" @paint.keyword
"if" @paint.keyword
"then" @paint.keyword
"else" @paint.keyword

; privacy: Local is the file's own
(sentence (attributes (legacy_attr) @_a (#eq? @_a "Local"))) @private
