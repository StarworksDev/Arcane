#! arcsyntax-test grammar="Markdown" marker="@@"
# Arcane text editor
@@ <- markup.heading.markdown
@@       ^^^^ markup.heading.markdown
Some **bold**, *italic*, ***both***, ~~gone~~ and `code` text.
@@ <- none
@@^^ none
@@   ^^^^^^^^ markup.bold.markdown
@@             ^^^^^^^^ markup.italic.markdown
@@                       ^^^^^^^^^^ markup.bold.italic.markdown
@@                                   ^^^^^^^^ markup.strikethrough.markdown
@@                                                ^^^^^^ markup.raw.inline.markdown
snake_case_name stays plain
@@ <- none
@@^^^^^^^^^^^^^ none
- item with [a link](https://arcane.dev/docs "Docs") :rocket:
@@ <- markup.list.unnumbered.markdown
@@           ^^^^^^ string.other.link.title.markdown
@@                   ^^^^^^^^^^^^^^^^^^^^^^^ markup.underline.link.markdown
@@                                                   ^^^^^^^^ constant.other.emoji.markdown
12. numbered
@@ <- markup.list.numbered.markdown
@@^ markup.list.numbered.markdown
> quoted text
@@ <- markup.quote.markdown
@@^^^^^^ none
  [ref]: https://example.com
@@ ^^^ string.other.link.title.markdown
@@       ^^^^^^^^^^^^^^^^^^^ markup.underline.link.markdown
```json
@@ <- markup.fenced_code.block.markdown
@@^^^^^ markup.fenced_code.block.markdown
{ "key": 42, "s": "a } b" }
@@ <- punctuation.section.json
@@^^^^^ entity.name.key.json
@@       ^^ constant.numeric.json
@@                ^^^^^^^ string.quoted.double.json
{ "open": "unterminated
@@        ^^^^^^^^^^^^^ string.quoted.double.json
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
After the fence **bold** again.
@@ <- none
@@^^^ none
@@              ^^^^^^^^ markup.bold.markdown
```lua
@@ <- markup.fenced_code.block.markdown
@@^^^^ markup.fenced_code.block.markdown
local x = nil -- note
@@ <- storage.type.lua
@@^^^ storage.type.lua
@@        ^^^ constant.language.lua
@@            ^^^^^^^ comment.line.double-dash.lua
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```text
@@ <- markup.fenced_code.block.markdown
@@^^^^^ markup.fenced_code.block.markdown
raw **not bold**
@@ <- markup.raw.block.markdown
@@^^^^^^^^^^^^^^ markup.raw.block.markdown
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
<!-- a
@@ <- comment.block.html
@@^^^^ comment.block.html
comment -->
@@ <- comment.block.html
@@^^^^^^^^^ comment.block.html
Inline <kbd>Ctrl</kbd> &amp; done
@@     ^^^^^ entity.name.tag.html
@@                     ^^^^^ constant.character.entity.html
---
@@ <- meta.separator.markdown
@@^ meta.separator.markdown
