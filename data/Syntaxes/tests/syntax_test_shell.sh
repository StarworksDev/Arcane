#! arcsyntax-test grammar="Shell" marker="#>"
#!/usr/bin/env bash
#> <- comment.line.shebang.shell
set -euo pipefail
#> <- support.function.builtin.shell
#>^ support.function.builtin.shell
ROOT="$HOME/arcane" # where it lives
#> <- variable.other.assignment.shell
#>^^ variable.other.assignment.shell
#>   ^ string.quoted.double.shell
#>    ^^^^^ variable.other.shell
#>         ^^^^^^^ string.quoted.double.shell
#>                  ^^^^^^^^^^^^^^^^ comment.line.number-sign.shell
for f in "$ROOT"/*.hlsl; do
#> <- keyword.control.shell
#>^ keyword.control.shell
#>    ^^ keyword.control.shell
#>        ^^^^^ variable.other.shell
#>                     ^ keyword.operator.shell
#>                       ^^ keyword.control.shell
  echo 'not $expanded' "${f%.hlsl}\"x" && count=$((count + 1))
#>^^^^ support.function.builtin.shell
#>     ^^^^^^^^^^^^^^^ string.quoted.single.shell
#>                      ^^^^^^^^^^ variable.other.shell
#>                                ^^ constant.character.escape.shell
#>                                     ^^ keyword.operator.shell
#>                                        ^^^^^ variable.other.assignment.shell
#>                                              ^^^ punctuation.definition.substitution.shell
#>                                                         ^ constant.numeric.shell
done
#> <- keyword.control.shell
#>^^ keyword.control.shell
deploy() { local target=$1; }
#>         ^^^^^ storage.type.shell
#>               ^^^^^^ variable.other.assignment.shell
#>                      ^^ variable.other.shell
exit 0
#> <- keyword.control.shell
#>^^ keyword.control.shell
#>   ^ constant.numeric.shell
