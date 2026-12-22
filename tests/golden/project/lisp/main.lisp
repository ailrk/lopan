(load "u.lisp")
(defun area (n) (+ (twice n) (inner n) (dup n)))
(defun shadow (twice) (+ twice 1))
