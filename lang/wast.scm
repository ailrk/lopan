; WebAssembly scripts (.wast: modules and the tests on them) for lopan-ts,
; read as .wat is (the grammar is .wat with the script around it). Capture names are explained in
; docs/frontends.md. A function or global is named by its $identifier;
; one exported (inline, or by an (export "x" (func $f)) of the module) is
; public, and a module that exports any keeps the rest private. A function
; the host gives (an import) is a definition here too: calls to it go to
; the import.

(module_field_func identifier: (identifier) @name) @def.fn
(module_field_func identifier: (identifier) (export)) @public
(module_field_global identifier: (identifier) @name) @def.var
(module_field_global identifier: (identifier) (export)) @public
(module_field_import (import_desc (import_desc_func_type (identifier) @name))) @def.fn
(module_field_export (export_desc (export_desc_func (index (identifier) @public.name))))
(module_field_export (export_desc (export_desc_global (index (identifier) @public.name))))

; parameters and locals are the function's own
(func_type_params_one (identifier) @local)
(func_locals_one (identifier) @local)

; a call names a function; any other $name is a use
(instr_plain (op_index) @_op (#eq? @_op "call") (index (identifier) @ref.call))
(index (identifier) @ref.use)

(comment_line) @doc
(comment_block) @doc

(comment_line) @paint.comment
(comment_block) @paint.comment
(string) @paint.string
(int) @paint.number
(float) @paint.number
(value_type) @paint.type
(op_index) @paint.keyword
(op_nullary) @paint.keyword
