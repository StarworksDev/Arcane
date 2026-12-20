#! arcsyntax-test grammar="Batch" marker="::>"
@echo off
::> <- keyword.operator.echo-off.batch
::>^^ support.function.builtin.batch
::>   ^^^ none
REM Build the shader set
::> <- comment.line.rem.batch
::>^^^^^^^^^^^^^^^^^^^^^ comment.line.rem.batch
:: colon comment
::> <- comment.line.colon.batch
setlocal EnableDelayedExpansion
::> <- support.function.builtin.batch
:loop
::> <- entity.name.label.batch
if "%~1"=="" goto :done
::> <- keyword.control.batch
::>^ string.quoted.double.batch
::> ^^^ variable.other.batch
::>     ^^ keyword.operator.batch
::>       ^^ string.quoted.double.batch
::>          ^^^^ keyword.control.batch
for %%f in (*.hlsl) do call compile.bat "%%f" !count!
::> <- keyword.control.batch
::> ^^^ variable.other.batch
::>     ^^ keyword.control.batch
::>                 ^^ keyword.control.batch
::>                    ^^^^ keyword.control.batch
::>                                     ^ string.quoted.double.batch
::>                                      ^^^ variable.other.batch
::>                                           ^^^^^^^ variable.other.batch
exit /b 1
::> <- keyword.control.batch
::>     ^ constant.numeric.batch
