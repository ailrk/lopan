# Translations

Each language is one file here, `<code>.txt`: `zh.txt`, `es.txt`. The
`language` setting (the `,` panel) picks one. Left empty, lopan follows
the system (`LC_ALL`, `LC_MESSAGES`, `LANG`), or the browser on the web. `zh_CN.UTF-8` uses `zh-CN.txt` if there is one, else `zh.txt`.

## The format

```
# 简体中文
# a note
Search   /<TAB>搜索   /
%u picked<TAB>已选 %u 个
```

- The first line is the language's own name for itself, shown in the
  setting.
- After that, one entry per line: the English exactly as it appears in
  the code, a tab, then the translation. Spaces matter, and those at
  either end have to stay (the tests check this): another text is put
  beside them. Only after a full-width colon (`：`) they may go.
- `\t` and `\n` stand for a tab and a line end. Lines starting with `#`
  are notes.
- `%u`, `%s`, `%.*s`, `%llu`... are filled in by the program. The
  translation has to keep all of them, in the same order (the tests
  check this).
- Keyboard keys stay as they are: "c to visit" keeps the `c`.
- Anything missing from a file stays in English, so a translation can be
  done bit by bit.

## Adding a language or a string

    tools/i18n-strings.sh                    every string in the window
    tools/i18n-strings.sh lang/i18n/de.txt   the ones de.txt is missing

`order` sets the order the setting cycles through.

In the code, a window string is written `TR("...")` and a printf format
`TRF("...")` (src/lopan_i18n.c). Plurals are two complete formats
(`n == 1 ? TRF("%u file") : TRF("%u files")`), never an added "s". After
adding a string, `tools/i18n-strings.sh lang/i18n/zh.txt` (and so on)
shows what needs translating; `just test` fails until every file has it.

## Fonts

The window uses DejaVu, which has no Chinese, Japanese or Korean glyphs.
The first time such a character is drawn, lopan looks for a fallback:
`$LOPAN_FONT_FALLBACK` (paths separated by `:`), `fonts/fallback.*` next
to these files, then whatever fontconfig offers for the language. The web
page downloads one (`lopan/fallback.ttc`) only for visitors whose browser
prefers one of those languages.
