#lang racket
(require "u.rkt")
(define (area n) (+ (twice n) (inner n) (secret n) (dup n)))
(define (shadow twice) (+ twice 1))
