# lopan in other languages

The window's words in a language are a file here, `<code>.txt`: `zh.txt`,
`es.txt`. The setting `language` (the `,` panel) picks one; empty, lopan
follows the system (`LC_ALL`, `LC_MESSAGES`, `LANG`), or in the web page
the browser. `zh_CN.UTF-8` uses `zh-CN.txt` if there is one, else `zh.txt`.

## The format

```
# 简体中文
# a note
Search   /<TAB>搜索   /
%u picked<TAB>已选 %u 个
```

- The first line is the language's name, in itself: the setting shows it.
- After that, a line an entry: the English exactly as the code has it, a
  tab, the translation. Spaces count, at either end too.
- `\t` and `\n` stand for a tab and a line end. Lines starting with `#`
  are notes.
- `%u`, `%s`, `%.*s`, `%llu`... are filled in by the program: the
  translation keeps every one, in the same order (the tests check).
- Keys stay keys: "c to visit" keeps the `c`.
- What a file does not have stays in English, so a translation can be
  finished a little at a time.

## Adding a language, or a word

    tools/i18n-strings.sh                    every text of the window
    tools/i18n-strings.sh lang/i18n/de.txt   those de.txt does not have yet

`order` lists the languages in the order the setting goes through them.

In the code, a text of the window is written `TR("...")`, a printf format
`TRF("...")` (src/lopan/lopan_i18n.c). A plural is two whole formats
(`n == 1 ? TRF("%u file") : TRF("%u files")`), never an "s" added. After
adding one, `tools/i18n-strings.sh lang/i18n/zh.txt` and the others show
what to translate; `just test` fails until every file has it.

## Fonts

The window draws with DejaVu, which has no Chinese, Japanese or Korean.
For those, lopan looks the first time such a character is drawn:
`$LOPAN_FONT_FALLBACK` (paths, `:` between), `fonts/fallback.*` beside
these files, then what fontconfig has for the language. The web page
fetches one (`lopan/fallback.ttc`) for readers whose browser asks for
those languages.
