# Gemini PSH preview

PSH is an independent, native PowerShell-style shell. It uses a small
object pipeline and selected cmdlet names. It does not include Microsoft's
PowerShell engine, .NET hosting, modules, or general PowerShell script semantics.

After rebuilding Gemini, launch it from the terminal with
`run PSH.ELF`. Run the example with
`run PSH.ELF /APPS/PSDEMO.PS1`. Type `exit` to leave the shell.

```powershell
Get-ChildItem /APPS | Where-Object { $_.Length -gt 1000 } | Sort-Object Length -Descending
Get-ChildItem /APPS | Select-Object -First 5
$files = Get-ChildItem /APPS
$files | ForEach-Object { $_.Name }
$files | Measure-Object -Property Length -Sum
Get-Content /APPS/PSDEMO.PS1
```

Supported commands are Get-ChildItem, Get-Content, Get-Location,
Set-Location, Write-Output, Get-Command, Where-Object, Select-Object,
Sort-Object, ForEach-Object and Measure-Object. Get-ChildItem objects
expose Name, Length, IsDirectory (also PSIsContainer), and FullName.
Where-Object supports -eq, -ne, -gt, -ge, -lt and -le. ForEach-Object
supports property extraction. Select-Object accepts one property or
-First. Sort-Object accepts one property and optional -Descending.
Measure-Object reports count and the sum of lengths.

Scripts are read one line at a time. Variables hold pipeline results.
The preview supports quoted arguments and comments, with limits of
1,024 objects per pipeline stage, four variables and 255 characters per
input line to Get-Content. Expressions, general script blocks, functions,
modules, .NET types, escaping and variable interpolation are unimplemented.
Many ordinary PowerShell scripts will need changes.

The normal build compiles `posix/psh.c` and packages `.PS1` files.
After an OS build, run `python tools/test_nim_boot.py --psh` to test
the preview in a disposable QEMU image.

For a full PowerShell port, Gemini would need a compatible modern .NET
runtime and the System.Management.Automation engine and dependencies.
The existing DotNetAnywhere port supports a much smaller .NET surface.
