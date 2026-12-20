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
```html
@@ <- markup.fenced_code.block.markdown
@@^^^^^ markup.fenced_code.block.markdown
<p class="x">Hi, if you</p>
@@ ^^^^^ entity.other.attribute-name.html
@@       ^^^ string.quoted.double.html
@@           ^^^^^^^^^^ none
@@                      ^^ entity.name.tag.html
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```svg
@@ <- markup.fenced_code.block.markdown
@@^^^^ markup.fenced_code.block.markdown
<svg id="logo"/>
@@^^ entity.name.tag.xml
@@   ^^ entity.other.attribute-name.xml
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```python
@@ <- markup.fenced_code.block.markdown
@@^^^^^^^ markup.fenced_code.block.markdown
def build(jobs: int) -> None:  # py
@@ <- storage.type.python
@@^ storage.type.python
@@  ^^^^^ entity.name.function.python
@@              ^^^ entity.name.type.python
@@                      ^^^^ constant.language.python
@@                             ^^^^ comment.line.number-sign.python
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```py
@@ <- markup.fenced_code.block.markdown
@@^^^ markup.fenced_code.block.markdown
import os
@@ <- keyword.control.import.python
@@^^^^ keyword.control.import.python
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```js
@@ <- markup.fenced_code.block.markdown
@@^^^ markup.fenced_code.block.markdown
const re = /a+/g; // js
@@ <- storage.type.js
@@^^^ storage.type.js
@@         ^^^^^ string.regexp.js
@@                ^^^^^ comment.line.double-slash.js
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```javascript
@@ <- markup.fenced_code.block.markdown
@@^^^^^^^^^^^ markup.fenced_code.block.markdown
let x = `open
@@ <- storage.type.js
@@^ storage.type.js
@@      ^^^^^ string.template.js
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
After the fence **bold** again.
@@ <- none
@@^^^ none
@@              ^^^^^^^^ markup.bold.markdown
```css
@@ <- markup.fenced_code.block.markdown
@@^^^^ markup.fenced_code.block.markdown
.card { color: #fff; }
@@ <- entity.other.attribute-name.class.css
@@^^^ entity.other.attribute-name.class.css
@@      ^^^^^ support.type.property-name.css
@@             ^^^^ constant.other.color.css
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```c
@@ <- markup.fenced_code.block.markdown
@@^^ markup.fenced_code.block.markdown
return 0x1F; /* c */
@@ <- keyword.control.c
@@^^^^ keyword.control.c
@@     ^^^^ constant.numeric.hex.c
@@           ^^^^^^^ comment.block.c
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```cpp
@@ <- markup.fenced_code.block.markdown
@@^^^^ markup.fenced_code.block.markdown
return nullptr; // cpp
@@ <- keyword.control.cpp
@@^^^^ keyword.control.cpp
@@              ^^^^^^ comment.line.double-slash.cpp
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```c++
@@ <- markup.fenced_code.block.markdown
@@^^^^ markup.fenced_code.block.markdown
return 0; // c++
@@ <- keyword.control.cpp
@@^^^^ keyword.control.cpp
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```ts
@@ <- markup.fenced_code.block.markdown
@@^^^ markup.fenced_code.block.markdown
let n: number = 1 as const;
@@ <- storage.type.ts
@@^ storage.type.ts
@@     ^^^^^^ support.type.primitive.ts
@@                ^^ keyword.operator.expression.ts
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```typescript
@@ <- markup.fenced_code.block.markdown
@@^^^^^^^^^^^ markup.fenced_code.block.markdown
interface Hub { name: string }
@@ <- storage.type.ts
@@^^^^^^^ storage.type.ts
@@        ^^^ entity.name.type.ts
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```rust
@@ <- markup.fenced_code.block.markdown
@@^^^^^ markup.fenced_code.block.markdown
fn main() { println!("hi"); }
@@ <- storage.type.rust
@@ ^^^^ entity.name.function.rust
@@          ^^^^^^^^ entity.name.function.macro.rust
@@                   ^^^^ string.quoted.double.rust
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
```rs
@@ <- markup.fenced_code.block.markdown
@@^^^ markup.fenced_code.block.markdown
/* open
@@ <- comment.block.rust
@@^^^^^ comment.block.rust
```
@@ <- markup.fenced_code.block.markdown
@@^ markup.fenced_code.block.markdown
