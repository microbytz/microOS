# Gemini PSH preview smoke test
Write-Output PSH:hello
$items = Write-Output gamma alpha beta
$items | Sort-Object Name | ForEach-Object { $_.Name }
$items | Measure-Object
Get-ChildItem /APPS/PSDEMO.PS1 | Where-Object { $_.IsDirectory -eq $false } | Select-Object -First 1 | ForEach-Object { $_.Name }
Get-Content /APPS/PSDEMO.PS1 | Select-Object -First 1
Write-Output PSH:done
