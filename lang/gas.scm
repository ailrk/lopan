; GNU assembler (AT&T syntax) for lopan-ts. Capture names are explained in
; docs/frontends.md. A label and the code under it, up to the next label,
; are one place (@open).

(label) @name @def.label @open

(instruction (instruction_name) @_i (#match? @_i "^(call|callq|bl|blr|jal)$") (symbol) @ref.call)
(symbol) @ref.use

(directive (directive_name) @_d (#any-of? @_d ".include" ".incbin") (string) @import.path)

(comment) @doc

(comment) @paint.comment
(string) @paint.string
(number) @paint.number
(register) @paint.type
(instruction_name) @paint.keyword
(directive_name) @paint.keyword
