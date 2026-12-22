(ns app.u)
(defn twice [x] (* x 2))
(defn outer [x]
  (letfn [(inner [y] y)]
    (inner x)))
(defn- secret [x] x)
