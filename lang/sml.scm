; Standard ML for lopan-ts. Capture names are explained in docs/frontends.md.
; Structures and signatures hold the rest; a datatype's constructors are its
; other names. A name written after a structure (Util.twice) is a member,
; and the structure is what it is written after.

(strbind name: (strid) @name) @def.namespace
(sigbind name: (sigid) @name) @def.interface
(fctbind name: (_) @name) @def.namespace
(fvalbind . (fmrule name: (vid) @name)) @def.fn
; a val at the top or in a structure (one in a let is the function's own)
(source_file (val_dec (valbind pat: (vid_pat (longvid (vid) @name)))) @def.var)
(struct_strexp (val_dec (valbind pat: (vid_pat (longvid (vid) @name)))) @def.var)
(datbind name: (tycon) @name) @def.data
(conbind name: (vid) @alias)
(typbind name: (tycon) @name) @def.type
(exbind name: (vid) @name) @def.type
(val_spec) @skip

; what a structure defines is its member: Util.twice
(struct_strexp (fun_dec (fvalbind) @member))
(struct_strexp (val_dec) @member)
(struct_strexp (datatype_dec (datbind) @member))
(struct_strexp (type_dec (typbind) @member))
(struct_strexp (exception_dec (exbind) @member))

; a function's arguments and what its let binds are its own
(fmrule arg: (vid_pat (longvid (vid) @local)))
(fmrule arg: (_ (vid_pat (longvid (vid) @local))))
(mrule (vid_pat (longvid (vid) @local)))
(let_exp dec: (val_dec (valbind pat: (vid_pat (longvid (vid) @local)))))
(let_exp) @scope

; what is applied is called; anything else named is used (not an operator: + is a name too)
(app_exp . (vid_exp (longvid (strid) @object . (vid) @ref.call.member (#match? @ref.call.member "^[A-Za-z]"))))
(app_exp . (vid_exp (longvid . (vid) @ref.call (#match? @ref.call "^[A-Za-z]"))))
(vid_exp (longvid (strid) @object . (vid) @ref.use.member (#match? @ref.use.member "^[A-Za-z]")))
(vid_exp (longvid . (vid) @ref.use (#match? @ref.use "^[A-Za-z]")))
(open_dec (longstrid (strid) @import.module))

(block_comment) @doc
(line_comment) @doc

(block_comment) @paint.comment
(line_comment) @paint.comment
(string_scon) @paint.string
(char_scon) @paint.string
(integer_scon) @paint.number
(real_scon) @paint.number
(word_scon) @paint.number
(tycon) @paint.type
"fun" @paint.keyword
"val" @paint.keyword
"let" @paint.keyword
"in" @paint.keyword
"end" @paint.keyword
"structure" @paint.keyword
"struct" @paint.keyword
"signature" @paint.keyword
"sig" @paint.keyword
"datatype" @paint.keyword
"type" @paint.keyword
"of" @paint.keyword
"fn" @paint.keyword
"case" @paint.keyword
"if" @paint.keyword
"then" @paint.keyword
"else" @paint.keyword
"and" @paint.keyword
"local" @paint.keyword
"open" @paint.keyword
"exception" @paint.keyword
"raise" @paint.keyword
"handle" @paint.keyword
"functor" @paint.keyword
