#! arcsyntax-test grammar="Python" marker="#>"
#!/usr/bin/env python3
#> <- comment.line.number-sign.python
#>^^^^^^^^^^^^^^^^^^^^ comment.line.number-sign.python
# Build helper for the Arcane SDK
#> <- comment.line.number-sign.python
#>^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ comment.line.number-sign.python
import os, sys
#> <- keyword.control.import.python
#>^^^^ keyword.control.import.python
#>     ^^ none
#>         ^^^ none
from pathlib import Path as P
#> <- keyword.control.import.python
#>^^ keyword.control.import.python
#>   ^^^^^^^ none
#>           ^^^^^^ keyword.control.import.python
#>                  ^^^^ none
#>                       ^^ keyword.control.import.python

def build(target: str, jobs: int = 8, *, flags: list[str] | None = None) -> dict[str, int]:
#> <- storage.type.python
#>^ storage.type.python
#>  ^^^^^ entity.name.function.python
#>       ^ none
#>        ^^^^^^ none
#>              ^ none
#>                ^^^ entity.name.type.python
#>                     ^^^^ none
#>                           ^^^ entity.name.type.python
#>                               ^ keyword.operator.python
#>                                 ^ constant.numeric.python
#>                                    ^ keyword.operator.python
#>                                       ^^^^^ none
#>                                              ^^^^ entity.name.type.python
#>                                                  ^ none
#>                                                   ^^^ entity.name.type.python
#>                                                      ^ none
#>                                                        ^ keyword.operator.python
#>                                                          ^^^^ constant.language.python
#>                                                               ^ keyword.operator.python
#>                                                                 ^^^^ constant.language.python
#>                                                                       ^^ keyword.operator.python
#>                                                                          ^^^^ entity.name.type.python
#>                                                                               ^^^ entity.name.type.python
#>                                                                                    ^^^ entity.name.type.python
#>                                                                                        ^ none
    """Build one target.
#>  ^^^^^^^^^^^^^^^^^^^^ comment.block.documentation.python
    Returns: the exit codes, as a dict."""
#> <- comment.block.documentation.python
#>^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ comment.block.documentation.python
    env = {"ARC_JOBS": str(jobs), 'mode': 0x1F, "n": 1_000_000}
#>  ^^^ none
#>      ^ keyword.operator.python
#>         ^^^^^^^^^^ string.quoted.double.python
#>                   ^ none
#>                     ^^^ entity.name.function.python
#>                         ^^^^ none
#>                                ^^^^^^ string.quoted.single.python
#>                                        ^^^^ constant.numeric.python
#>                                              ^^^ string.quoted.double.python
#>                                                   ^^^^^^^^^ constant.numeric.python
    if jobs > 1 and not flags:
#>  ^^ keyword.control.python
#>     ^^^^ none
#>          ^ keyword.operator.python
#>            ^ constant.numeric.python
#>              ^^^ keyword.operator.logical.python
#>                  ^^^ keyword.operator.logical.python
#>                      ^^^^^ none
#>                           ^ none
        print(f"building {target} with {jobs} jobs\n")
#>      ^^^^^ entity.name.function.python
#>            ^^^^^^^^^^ string.quoted.double.format.python
#>                       ^ string.quoted.double.format.python
#>                        ^^^^^^ none
#>                              ^ string.quoted.double.format.python
#>                                ^^^^ string.quoted.double.format.python
#>                                      ^^^^ none
#>                                                ^^^ string.quoted.double.format.python
#>                                                   ^ none
    elif target.endswith(".dll"):
#>  ^^^^ keyword.control.python
#>       ^^^^^^ none
#>              ^^^^^^^^ entity.name.function.python
#>                       ^^^^^^ string.quoted.double.python
        return [x * 2 for x in range(10) if x % 3]
#>      ^^^^^^ keyword.control.python
#>                ^ keyword.operator.python
#>                  ^ constant.numeric.python
#>                    ^^^ keyword.control.python
#>                          ^^ keyword.operator.logical.python
#>                             ^^^^^ entity.name.function.python
#>                                   ^^ constant.numeric.python
#>                                       ^^ keyword.control.python
#>                                            ^ keyword.operator.python
    else:
#>  ^^^^ keyword.control.python
#>      ^ none
        raise ValueError(r"bad\d" + u'x' + b"raw")
#>      ^^^^^ keyword.control.python
#>            ^^^^^^^^^^ entity.name.function.python
#>                       ^ storage.type.string.python
#>                        ^^^^^^^ string.quoted.double.python
#>                                ^ keyword.operator.python
#>                                  ^^^^ string.quoted.single.python
#>                                          ^^^^^ string.quoted.double.python
    total: int = sum(len(f) for f in flags)  # running count
#>  ^^^^^ none
#>         ^^^ entity.name.type.python
#>             ^ keyword.operator.python
#>               ^^^ entity.name.function.python
#>                   ^^^ entity.name.function.python
#>                          ^^^ keyword.control.python
#>                                ^^ keyword.operator.logical.python
#>                                           ^^^^^^^^^^^^^^^ comment.line.number-sign.python
    return {"total": total, "ok": True, "failed": False}
#>          ^^^^^^^ string.quoted.double.python
#>                   ^^^^^ none
#>                                ^^^^ constant.language.python
#>                                                ^^^^^ constant.language.python

class Builder(Base, metaclass=Meta):
#> <- storage.type.python
#>^^^ storage.type.python
#>    ^^^^^^^ entity.name.type.python
#>            ^^^^ none
#>                  ^^^^^^^^^^^^^^ none
#>                                 ^ none
    @property
#>   ^^^^^^^^ none
    def name(self) -> str:
#>  ^^^ storage.type.python
#>      ^^^^ entity.name.function.python
#>           ^^^^ variable.language.self.python
#>                 ^^ keyword.operator.python
#>                    ^^^ entity.name.type.python
        return self._name or 'unnamed'
#>             ^^^^ variable.language.self.python
#>                  ^^^^^ none
#>                        ^^ keyword.operator.logical.python
#>                           ^^^^^^^^^ string.quoted.single.python
    async def run(self, step=0b1010, mask=0o17):
#>  ^^^^^ keyword.control.python
#>        ^^^ storage.type.python
#>            ^^^ entity.name.function.python
#>                ^^^^ variable.language.self.python
#>                           ^^^^^^ constant.numeric.python
#>                                        ^^^^ constant.numeric.python
        await self.step(-1, 2.5e3, .5)
#>      ^^^^^ keyword.control.python
#>                 ^^^^ entity.name.function.python
#>                      ^ constant.numeric.python
#>                       ^ constant.numeric.python
#>                          ^^^^^ constant.numeric.python
#>                                 ^^ constant.numeric.python
        key = lambda item: item[1]
#>      ^^^ none
#>            ^^^^^^ storage.type.python

data = {"a": [1, {"b": 2}], "c": 3}
#>      ^^^ string.quoted.double.python
#>            ^ constant.numeric.python
#>                ^^^ string.quoted.double.python
#>                     ^ constant.numeric.python
#>                          ^^^ string.quoted.double.python
#>                               ^ constant.numeric.python
items = data["a"][1:2]
#>                ^ constant.numeric.python
#>                  ^ constant.numeric.python
cfg = {
    "jobs": 8,  # the default
#>  ^^^^^^ string.quoted.double.python
#>          ^ constant.numeric.python
#>              ^^^^^^^^^^^^^ comment.line.number-sign.python
}
global counter
#> <- storage.modifier.global.python
#>^^^^ storage.modifier.global.python
with open(path) as fh:
#> <- keyword.control.python
#>^^ keyword.control.python
#>   ^^^^ entity.name.function.python
#>              ^^ keyword.control.import.python
    text = fh.read()
#>  ^^^^ none
#>            ^^^^ entity.name.function.python
try:
#> <- keyword.control.python
#>^ keyword.control.python
except (OSError, KeyError) as err:
#> <- keyword.control.python
#>^^^^ keyword.control.python
#>      ^^^^^^^ none
#>                         ^^ keyword.control.import.python
finally:
#> <- keyword.control.python
#>^^^^^ keyword.control.python
    pass
#>  ^^^^ keyword.control.python
match command:
#> <- keyword.control.python
#>^^^ keyword.control.python
#>    ^^^^^^^ none
    case "go":
#>  ^^^^ keyword.control.python
#>       ^^^^ string.quoted.double.python
query = """
#> <- none
#>^^^ none
#>      ^^^ string.quoted.double.block.python
SELECT 'a' FROM t -- # not a comment
#> <- string.quoted.double.block.python
#>^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ string.quoted.double.block.python
"""
#> <- string.quoted.double.block.python
#>^ string.quoted.double.block.python
notes = '''single
#>      ^^^^^^^^^ string.quoted.single.block.python
block'''
#> <- string.quoted.single.block.python
#>^^^^^^ string.quoted.single.block.python
broken = "unterminated
#>       ^^^^^^^^^^^^^ string.quoted.double.python
after = 1
#> <- none
#>^^^ none
#>      ^ constant.numeric.python
label = f'{name!r:>10}' + F"no"
#>      ^^ string.quoted.single.format.python
#>         ^^^^ none
#>             ^ keyword.operator.python
#>                ^ keyword.operator.python
#>                 ^^ constant.numeric.python
#>                   ^ string.quoted.single.format.python
#>                    ^ string.quoted.single.format.python
#>                         ^^^^ string.quoted.double.python
