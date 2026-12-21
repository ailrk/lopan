; Scheme and Racket for lopan-ts. Capture names are explained in
; docs/frontends.md. Everything is a list: a definition is a list that
; starts with a defining word.

; ---- definitions ----

(program (list . (symbol) @_d (#any-of? @_d "define" "define-syntax" "define-syntax-rule" "define-values" "define/contract" "defmacro")
  . (list . (symbol) @name)) @def.fn)
(program (list . (symbol) @_d (#any-of? @_d "define" "define-syntax" "define-record-type" "struct" "define-struct" "define/contract" "define-generics")
  . (symbol) @name) @def.var)

; ---- mentions ----

(list . (symbol) @ref.call)
(symbol) @ref.use

(list . (symbol) @_r (#any-of? @_r "require" "load" "include" "import") (string) @import.path)

; ---- names that stay inside a function ----

(list . (symbol) @_d (#eq? @_d "define") . (list . (symbol) (symbol) @local))
(list . (symbol) @_l (#any-of? @_l "lambda" "λ") . (list (symbol) @local))
(list . (symbol) @_l (#any-of? @_l "let" "let*" "letrec" "letrec*" "parameterize") . (list (list . (symbol) @local)))
(list . (symbol) @_l (#any-of? @_l "let" "let*" "letrec") . (symbol) . (list (list . (symbol) @local)))

(comment) @doc

; ---- colours ----

(comment) @paint.comment
(block_comment) @paint.comment
(string) @paint.string
(character) @paint.string
(number) @paint.number
(boolean) @paint.number
(list . (symbol) @paint.keyword (#any-of? @paint.keyword "define" "lambda" "λ" "let" "let*" "letrec" "if" "cond" "else" "case" "when" "unless" "begin" "set!" "quote" "define-syntax" "syntax-rules" "require" "provide" "struct" "match" "for" "do"))

; privacy: a Racket module that provides names keeps the rest to itself
(list . (symbol) @_p (#eq? @_p "provide") (symbol) @public.name)
