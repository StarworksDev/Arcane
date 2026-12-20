#! arcsyntax-test grammar="JavaScript" marker="//>"
#!/usr/bin/env node
//> <- comment.line.shebang.js
//>^^^^^^^^^^^^^^^^ comment.line.shebang.js
// Arcane Hub release helper
//> <- comment.line.double-slash.js
//>^^^^^^^^^^^^^^^^^^^^^^^^^ comment.line.double-slash.js
import { readFile } from "node:fs/promises";
//> <- keyword.control.import.js
//>^^^ keyword.control.import.js
//>    ^ none
//>      ^^^^^^^^ none
//>                 ^^^^ keyword.control.import.js
//>                      ^^^^^^^^^^^^^^^^^^ string.quoted.double.js
export default async function main(args = [], opts) {
//> <- keyword.control.import.js
//>^^^ keyword.control.import.js
//>    ^^^^^^^ keyword.control.js
//>            ^^^^^ storage.modifier.js
//>                  ^^^^^^^^ storage.type.js
//>                           ^^^^ entity.name.function.js
//>                                ^^^^ none
//>                                     ^ keyword.operator.js
/* a block comment
//> <- comment.block.js
//>^^^^^^^^^^^^^^^ comment.block.js
   over two lines */ const re = /^v(\d+)\.[0-9/]+$/gi, half = 10 / 2 / 5;
//> <- comment.block.js
//>^^^^^^^^^^^^^^^^^ comment.block.js
//>                  ^^^^^ storage.type.js
//>                        ^^ none
//>                             ^^^^^^^^^^^^^^^^^^^^^ string.regexp.js
//>                                                    ^^^^ none
//>                                                           ^^ constant.numeric.js
//>                                                              ^ keyword.operator.js
//>                                                                ^ constant.numeric.js
//>                                                                  ^ keyword.operator.js
//>                                                                    ^ constant.numeric.js
  let total = 0x1F + 0b1010 + 1_000n - .5 + 2.5e3;
//>^^ storage.type.js
//>   ^^^^^ none
//>           ^^^^ constant.numeric.js
//>                ^ keyword.operator.js
//>                  ^^^^^^ constant.numeric.js
//>                           ^^^^^^ constant.numeric.js
//>                                  ^ keyword.operator.js
//>                                    ^^ constant.numeric.js
//>                                         ^^^^^ constant.numeric.js
  const text = 'it\'s "quoted"' + `template ${total}
//>^^^^ storage.type.js
//>            ^^^^^^^^^^^^^^^^ string.quoted.single.js
//>                               ^^^^^^^^^^^^^^^^^^ string.template.js
    spans lines` + "unterminated
//> <- string.template.js
//>^^^^^^^^^^^^^ string.template.js
//>              ^ keyword.operator.js
//>                ^^^^^^^^^^^^^ string.quoted.double.js
  for (const item of items) if (item instanceof Error || typeof item === "string") continue;
//>^^ keyword.control.js
//>    ^^^^^ storage.type.js
//>          ^^^^ none
//>               ^^ keyword.operator.expression.js
//>                  ^^^^^ none
//>                         ^^ keyword.control.js
//>                                  ^^^^^^^^^^ keyword.operator.expression.js
//>                                             ^^^^^ none
//>                                                   ^^ keyword.operator.js
//>                                                      ^^^^^^ keyword.operator.expression.js
//>                                                                  ^^^ keyword.operator.js
//>                                                                      ^^^^^^^^ string.quoted.double.js
//>                                                                                ^^^^^^^^ keyword.control.js
  while (!done) { await this.step(null, undefined, true, false, NaN); }
//>^^^^ keyword.control.js
//>      ^ keyword.operator.js
//>               ^^^^^ keyword.control.js
//>                     ^^^^ variable.language.js
//>                          ^^^^ entity.name.function.js
//>                               ^^^^ constant.language.js
//>                                     ^^^^^^^^^ constant.language.js
//>                                                ^^^^ constant.language.js
//>                                                      ^^^^^ constant.language.js
//>                                                             ^^^ constant.language.js
  try { throw new TypeError(`bad`); } catch (err) { return void 0; } finally { delete cache[key]; }
//>^^ keyword.control.js
//>     ^^^^^ keyword.control.js
//>           ^^^ keyword.operator.expression.js
//>               ^^^^^^^^^ entity.name.function.js
//>                         ^^^^^ string.template.js
//>                                   ^^^^^ keyword.control.js
//>                                                 ^^^^^^ keyword.control.js
//>                                                        ^^^^ keyword.operator.expression.js
//>                                                             ^ constant.numeric.js
//>                                                                  ^^^^^^^ keyword.control.js
//>                                                                            ^^^^^^ keyword.operator.expression.js
}
class Release extends Base { static get version() { return super.version; } }
//> <- storage.type.js
//>^^ storage.type.js
//>   ^^^^^^^ none
//>           ^^^^^^^ storage.modifier.js
//>                          ^^^^^^ storage.modifier.js
//>                                 ^^^ storage.modifier.js
//>                                     ^^^^^^^ entity.name.function.js
//>                                                        ^^^^^ variable.language.js
const ok = /[/]+/.test(path) && x.split(/,\s*/);
//>        ^^^^^^ string.regexp.js
//>               ^^^^ entity.name.function.js
//>                          ^^ keyword.operator.js
//>                               ^^^^^ entity.name.function.js
//>                                     ^^^^^^ string.regexp.js
switch (kind) { case 1: break; default: yield* arguments; }
//> <- keyword.control.js
//>^^^ keyword.control.js
//>             ^^^^ keyword.control.js
//>                  ^ constant.numeric.js
//>                     ^^^^^ keyword.control.js
//>                            ^^^^^^^ keyword.control.js
//>                                     ^^^^^ keyword.control.js
//>                                            ^^^^^^^^^ variable.language.js
var x = 1; // trailing
//> <- storage.type.js
//>        ^^^^^^^^^^^ comment.line.double-slash.js
