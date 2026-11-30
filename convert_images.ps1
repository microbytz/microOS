Add-Type -AssemblyName System.Drawing

# Convert file system icon
$png1 = [System.Drawing.Image]::FromFile("C:\Users\PAWAN SRIVASTAVA\Downloads\ChatGPT Image Aug 8, 2026, 12_34_01 AM.png")
$png1.Save("C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\filesystem_icon.bmp", [System.Drawing.Imaging.ImageFormat]::Bmp)
$png1.Dispose()
Write-Output "Converted file system icon"

# Convert text editor icon
$png2 = [System.Drawing.Image]::FromFile("C:\Users\PAWAN SRIVASTAVA\Downloads\ChatGPT Image Aug 8, 2026, 12_36_36 AM.png")
$png2.Save("C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\texteditor_icon.bmp", [System.Drawing.Imaging.ImageFormat]::Bmp)
$png2.Dispose()
Write-Output "Converted text editor icon"

# Convert calculator icon
$png3 = [System.Drawing.Image]::FromFile("C:\Users\PAWAN SRIVASTAVA\Downloads\ChatGPT Image Aug 8, 2026, 12_39_11 AM.png")
$png3.Save("C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\calculator_icon.bmp", [System.Drawing.Imaging.ImageFormat]::Bmp)
$png3.Dispose()
Write-Output "Converted calculator icon"