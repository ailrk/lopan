; NASM assembly for lopan-ts. Capture names are explained in
; docs/frontends.md. A label and the code under it, up to the next label,
; are one place (@open).

(source_line (label name: (word) @name)) @def.label
(source_line (label)) @open
(preproc_def name: (word) @name) @def.macro
(preproc_multiline_macro name: (word) @name) @def.macro

(actual_instruction instruction: (word) @_i (#match? @_i "^([cC][aA][lL][lL])$") operands: (operands (operand (word) @ref.call)))
(operand (word) @ref.use)

(preproc_include path: (string_literal) @import.path)

(comment) @doc

(comment) @paint.comment
(string_literal) @paint.string
(number_literal) @paint.number
(register) @paint.type
(actual_instruction instruction: (word) @paint.keyword)
