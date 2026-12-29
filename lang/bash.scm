; Shell (bash, sh) for lopan-ts. Capture names are explained in docs/frontends.md.

(function_definition name: (word) @name) @def.fn

(command name: (command_name (word) @ref.call))
; trap NAME SIGNAL: called when that comes
(command name: (command_name (word) @_c) . argument: (word) @ref.call (#eq? @_c "trap"))

; source file, . file
(command name: (command_name (word) @_s (#any-of? @_s "source" ".")) argument: (word) @import.text)
(command name: (command_name (word) @_s (#any-of? @_s "source" ".")) argument: (string (string_content) @import.text))

(comment) @doc

(comment) @paint.comment
(string) @paint.string
(raw_string) @paint.string
(number) @paint.number
(variable_name) @paint.type
"if" @paint.keyword
"then" @paint.keyword
"else" @paint.keyword
"elif" @paint.keyword
"fi" @paint.keyword
"for" @paint.keyword
"while" @paint.keyword
"until" @paint.keyword
"do" @paint.keyword
"done" @paint.keyword
"case" @paint.keyword
"esac" @paint.keyword
"in" @paint.keyword
"function" @paint.keyword
"return" @paint.keyword
"local" @paint.keyword
"export" @paint.keyword
"readonly" @paint.keyword
"declare" @paint.keyword
"select" @paint.keyword
