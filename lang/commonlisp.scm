; Common Lisp for lopan-ts. Capture names are explained in docs/frontends.md.

; ---- definitions ----

(source (list_lit (defun (defun_header function_name: (sym_lit) @name))) @def.fn)
(source (list_lit . value: (sym_lit) @_d
  (#any-of? @_d "defparameter" "defvar" "defconstant" "defclass" "defstruct" "define-condition" "deftype" "defpackage" "defsetf" "DEFPARAMETER" "DEFVAR" "DEFCONSTANT" "DEFCLASS" "DEFSTRUCT")
  . value: (sym_lit) @name) @def.var)
(source (list_lit . value: (sym_lit) @_d (#any-of? @_d "defstruct" "DEFSTRUCT") . value: (list_lit . value: (sym_lit) @name)) @def.var)

; ---- mentions ----

(list_lit . value: (sym_lit) @ref.call)
(sym_lit) @ref.use

(list_lit . value: (sym_lit) @_l (#any-of? @_l "load" "LOAD") . value: (str_lit) @import.path)

; ---- names that stay inside a function ----

(defun_header lambda_list: (list_lit value: (sym_lit) @local))
(defun_header lambda_list: (list_lit value: (list_lit . value: (sym_lit) @local)))
(list_lit . value: (sym_lit) @_l (#any-of? @_l "let" "let*" "LET" "LET*") . value: (list_lit value: (list_lit . value: (sym_lit) @local)))
(list_lit . value: (sym_lit) @_l (#any-of? @_l "lambda" "LAMBDA" "dolist" "dotimes") . value: (list_lit . value: (sym_lit) @local))

(comment) @doc
(block_comment) @doc

; ---- colours ----

(comment) @paint.comment
(block_comment) @paint.comment
(str_lit) @paint.string
(char_lit) @paint.string
(num_lit) @paint.number
(kwd_lit) @paint.type
(defun_keyword) @paint.keyword
(list_lit . value: (sym_lit) @paint.keyword (#any-of? @paint.keyword "let" "let*" "lambda" "if" "cond" "when" "unless" "progn" "setf" "setq" "loop" "dolist" "dotimes" "case" "defparameter" "defvar" "defconstant" "defclass" "defstruct" "in-package" "defpackage" "labels" "flet"))
