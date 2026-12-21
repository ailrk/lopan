; Agda for lopan-ts. Capture names are explained in docs/frontends.md.
; A signature and the clauses under it have one name and sit together:
; lopan joins them into one node.

(source_file (function (lhs (function_name (atom (qid) @name)))) @def.fn)
(source_file (function (lhs . (_ . (qid) @name))) @def.fn)
(data (data_name) @name) @def.data
(record (record_name (qid) @name)) @def.struct
(postulate (function (lhs (function_name (atom (qid) @alias)))))
(data (function (lhs (function_name (atom (qid) @alias)))))

; a clause's patterns (after the function's name) are its own names
(lhs (_) (_ (qid) @local))
(function) @scope

(qid) @ref.use

(import (module_name (qid) @import.module))

(comment) @doc

(comment) @paint.comment
(literal) @paint.number
(SetN) @paint.type
"module" @paint.keyword
"where" @paint.keyword
"open" @paint.keyword
"import" @paint.keyword
"data" @paint.keyword
"record" @paint.keyword
"field" @paint.keyword
"postulate" @paint.keyword
"let" @paint.keyword
"in" @paint.keyword
"with" @paint.keyword
"using" @paint.keyword
"hiding" @paint.keyword
"renaming" @paint.keyword
"public" @paint.keyword
"private" @paint.keyword
"mutual" @paint.keyword
"infix" @paint.keyword
"infixl" @paint.keyword
"infixr" @paint.keyword
"constructor" @paint.keyword
"instance" @paint.keyword
"forall" @paint.keyword
