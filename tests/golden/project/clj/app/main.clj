(ns app.main
  (:require [app.u :refer [twice]]))
(defn area [n] (+ (twice n) (inner n) (secret n) (dup n)))
(defn shadow [twice] (+ twice 1))
