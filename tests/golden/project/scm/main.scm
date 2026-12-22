(load "u.scm")
(define (area n) (+ (twice n) (inner n) (dup n)))
(define (shadow twice) (+ twice 1))
