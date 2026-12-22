(defun twice (x) (* x 2))
(defun outer (x)
  (flet ((inner (y) y))
    (inner x)))
