#! arcsyntax-test grammar="TypeScript" marker="//>"
// Hub release manifest types
//> <- comment.line.double-slash.ts
//>^^^^^^^^^^^^^^^^^^^^^^^^^^ comment.line.double-slash.ts
import type { Manifest } from "./manifest";
//> <- keyword.control.import.ts
//>^^^ keyword.control.import.ts
//>    ^^^^ none
//>           ^^^^^^^^ entity.name.type.ts
//>                      ^^^^ keyword.control.import.ts
//>                           ^^^^^^^^^^^^ string.quoted.double.ts
export interface Release<T extends object = {}> extends Base, Signed {
//> <- keyword.control.import.ts
//>^^^ keyword.control.import.ts
//>    ^^^^^^^^^ storage.type.ts
//>              ^^^^^^^ entity.name.type.ts
//>                     ^ keyword.operator.ts
//>                      ^ entity.name.type.ts
//>                        ^^^^^^^ storage.modifier.ts
//>                                ^^^^^^ support.type.primitive.ts
//>                                             ^^^^^^^ storage.modifier.ts
//>                                                     ^^^^ entity.name.type.ts
//>                                                           ^^^^^^ entity.name.type.ts
  readonly version: string;
//>^^^^^^^ storage.modifier.ts
//>        ^^^^^^^ none
//>                 ^^^^^^ support.type.primitive.ts
  assets?: Array<{ name: string; size: number }> | null;
//>^^^^^ none
//>     ^ none
//>        ^^^^^ entity.name.type.ts
//>                ^^^^ none
//>                                    ^^^^^^ support.type.primitive.ts
//>                                              ^ keyword.operator.ts
//>                                                ^^^^ constant.language.ts
}
export type Channel = "stable" | 'beta' | `nightly-${number}`;
//>    ^^^^ storage.type.ts
//>         ^^^^^^^ entity.name.type.ts
//>                 ^ keyword.operator.ts
//>                   ^^^^^^^^ string.quoted.double.ts
//>                              ^^^^^^ string.quoted.single.ts
//>                                       ^^^^^^^^^^^^^^^^^^^ string.template.ts
declare namespace Hub { const MAX_RETRIES: 3; }
//> <- storage.modifier.ts
//>^^^^ storage.modifier.ts
//>     ^^^^^^^^^ storage.type.ts
//>               ^^^ entity.name.type.ts
//>                     ^^^^^ storage.type.ts
//>                           ^^^^^^^^^^^ none
//>                                        ^ constant.numeric.ts
enum Arch { X64 = 0x1, Arm64 = 2 }
//> <- storage.type.ts
//>^ storage.type.ts
//>  ^^^^ entity.name.type.ts
//>         ^^^ none
//>               ^^^ constant.numeric.ts
//>                    ^^^^^ entity.name.type.ts
@Component({ selector: "hub-app" })
//> <- entity.name.function.decorator.ts
//>^^^^^^^ entity.name.function.decorator.ts
//>          ^^^^^^^^ none
export abstract class Updater implements Checker {
//>    ^^^^^^^^ storage.modifier.ts
//>             ^^^^^ storage.type.ts
//>                   ^^^^^^^ entity.name.type.ts
//>                           ^^^^^^^^^^ storage.modifier.ts
//>                                      ^^^^^^^ entity.name.type.ts
  private static override cache = new Map<string, unknown>();
//>^^^^^^ storage.modifier.ts
//>       ^^^^^^ storage.modifier.ts
//>              ^^^^^^^^ storage.modifier.ts
//>                       ^^^^^ none
//>                               ^^^ keyword.operator.expression.ts
//>                                   ^^^ entity.name.type.ts
//>                                       ^^^^^^ support.type.primitive.ts
//>                                               ^^^^^^^ support.type.primitive.ts
  protected async check(url: URL, retries = 3): Promise<boolean | never> {
//>^^^^^^^^ storage.modifier.ts
//>         ^^^^^ storage.modifier.ts
//>               ^^^^^ entity.name.function.ts
//>                          ^^^ none
//>                                         ^ constant.numeric.ts
//>                                             ^^^^^^^ entity.name.type.ts
//>                                                     ^^^^^^^ support.type.primitive.ts
//>                                                               ^^^^^ support.type.primitive.ts
    const body = (await fetch(url)).json() as Manifest satisfies object;
//> ^^^^^ storage.type.ts
//>               ^^^^^ keyword.control.ts
//>                     ^^^^^ entity.name.function.ts
//>                                 ^^^^ entity.name.function.ts
//>                                        ^^ keyword.operator.expression.ts
//>                                           ^^^^^^^^ entity.name.type.ts
//>                                                    ^^^^^^^^^ keyword.operator.expression.ts
    if (!isRelease(body) || /^v\d+/.test(body.tag)) return false; /* block
//> ^^ keyword.control.ts
//>      ^^^^^^^^^ entity.name.function.ts
//>                         ^^^^^^^ string.regexp.ts
//>                                                 ^^^^^^ keyword.control.ts
//>                                                        ^^^^^ constant.language.ts
//>                                                               ^^^^^^^^ comment.block.ts
       comment */ let k: keyof typeof body, n: bigint = 10n, a: any;
//> <- comment.block.ts
//>^^^^^^^^^^^^^^ comment.block.ts
//>               ^^^ storage.type.ts
//>                      ^^^^^ keyword.operator.expression.ts
//>                            ^^^^^^ keyword.operator.expression.ts
//>                                            ^^^^^^ support.type.primitive.ts
//>                                                     ^^^ constant.numeric.ts
//>                                                             ^^^ support.type.primitive.ts
    return this.cache.get(k) !== undefined;
//> ^^^^^^ keyword.control.ts
//>        ^^^^ variable.language.ts
//>                   ^^^ storage.modifier.ts
//>                          ^^^ keyword.operator.ts
//>                              ^^^^^^^^^ constant.language.ts
  }
}
function isRelease(x: unknown): x is Release { return typeof x === "object"; }
//> <- storage.type.ts
//>^^^^^ storage.type.ts
//>      ^^^^^^^^^ entity.name.function.ts
//>                   ^^^^^^^ support.type.primitive.ts
//>                               ^^ keyword.operator.expression.ts
//>                                  ^^^^^^^ entity.name.type.ts
//>                                                                ^^^^^^^^ string.quoted.double.ts
let s = "unterminated
//>     ^^^^^^^^^^^^^ string.quoted.double.ts
const ok = 1;
//> <- storage.type.ts
//>^^ storage.type.ts
//>        ^ constant.numeric.ts
