#lang racket
(provide twice outer)
(define (twice x) (* x 2))
(define (outer x)
  (define (inner y) y)
  (inner x))
(define (secret x) x)
