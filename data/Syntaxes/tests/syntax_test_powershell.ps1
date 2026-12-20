#! arcsyntax-test grammar="PowerShell" marker="#>>"
<# Synopsis:
#>> <- comment.block.powershell
   builds the editor #>
#>>^^^^^^^^^^^^^^^^^^^^ comment.block.powershell
param([string]$Config = 'Debug', [switch]$Clean)
#>> <- keyword.control.powershell
#>>   ^^^^^^^^ storage.type.powershell
#>>           ^^^^^^^ variable.other.readwrite.powershell
#>>                     ^^^^^^^ string.quoted.single.powershell
$env:ARCANE_SDK = "D:\dev\$Config`n"
#>> <- variable.other.readwrite.powershell
#>>^^^^^^^^^^^^ variable.other.readwrite.powershell
#>>             ^ keyword.operator.powershell
#>>               ^^^^^^^^ string.quoted.double.powershell
#>>                       ^^^^^^^ variable.other.readwrite.powershell
#>>                              ^^ constant.character.escape.powershell
#>>                                ^ string.quoted.double.powershell
if ($Clean -and (Test-Path $out)) { Remove-Item -Recurse $out } # tidy
#>> <- keyword.control.powershell
#>>        ^^^^ keyword.operator.comparison.powershell
#>>              ^^^^^^^^^ support.function.cmdlet.powershell
#>>                                 ^^^^^^^^^^^ support.function.cmdlet.powershell
#>>                                             ^^^^^^^^ variable.parameter.powershell
#>>                                                             ^^^^^^ comment.line.number-sign.powershell
$count = $null -eq $x ? 0x1F : 2MB
#>>      ^^^^^ constant.language.powershell
#>>            ^^^ keyword.operator.comparison.powershell
#>>                     ^^^^ constant.numeric.powershell
#>>                            ^^^ constant.numeric.powershell
$text = @"
#>>     ^^ string.quoted.double.heredoc.powershell
value $count here
#>> <- string.quoted.double.heredoc.powershell
#>>   ^^^^^^ variable.other.readwrite.powershell
"@
#>> <- string.quoted.double.heredoc.powershell
