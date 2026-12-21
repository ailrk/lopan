; Clojure for lopan-ts. Capture names are explained in docs/frontends.md.

(source (list_lit . value: (sym_lit) @_d (#any-of? @_d "defn" "defn-" "defmacro" "defmulti" "defmethod" "deftest")
  . value: (sym_lit) @name) @def.fn)
(source (list_lit . value: (sym_lit) @_d (#any-of? @_d "def" "defonce" "defprotocol" "defrecord" "deftype" "defstruct" "definterface")
  . value: (sym_lit) @name) @def.var)

(list_lit . value: (sym_lit name: (sym_name) @ref.call))
(sym_lit name: (sym_name) @ref.use)

(comment) @doc

(comment) @paint.comment
(str_lit) @paint.string
(regex_lit) @paint.string
(char_lit) @paint.string
(num_lit) @paint.number
(bool_lit) @paint.number
(nil_lit) @paint.number
(kwd_lit) @paint.type
(list_lit . value: (sym_lit) @paint.keyword (#any-of? @paint.keyword "defn" "defn-" "def" "defmacro" "defonce" "fn" "let" "if" "when" "cond" "case" "do" "loop" "recur" "ns" "for" "doseq" "try" "catch" "throw" "defprotocol" "defrecord" "deftest"))

; privacy: defn- is its namespace's own
((list_lit . value: (sym_lit) @_d) @private (#any-of? @_d "defn-" "defmacro-"))

; the parameters of a function
(list_lit value: (sym_lit) @_d (#any-of? @_d "defn" "defn-" "fn" "defmacro" "defmethod") value: (vec_lit value: (sym_lit) @local))
