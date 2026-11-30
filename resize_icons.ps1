Add-Type -AssemblyName System.Drawing

# Function to resize image to icon size
function Resize-Image {
    param([string]$inputPath, [string]$outputPath, [int]$width, [int]$height)
    
    $original = [System.Drawing.Image]::FromFile($inputPath)
    $bmp = New-Object System.Drawing.Bitmap($width, $height)
    
    $graphics = [System.Drawing.Graphics]::FromImage($bmp)
    $graphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $graphics.DrawImage($original, 0, 0, $width, $height)
    
    $bmp.Save($outputPath, [System.Drawing.Imaging.ImageFormat]::Bmp)
    
    $graphics.Dispose()
    $bmp.Dispose()
    $original.Dispose()
}

# Resize all icons to 64x64 (reasonable icon size)
Resize-Image "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\filesystem_icon.bmp" `
             "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\filesystem_icon_64.bmp" 64 64

Resize-Image "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\texteditor_icon.bmp" `
             "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\texteditor_icon_64.bmp" 64 64

Resize-Image "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\calculator_icon.bmp" `
             "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\calculator_icon_64.bmp" 64 64

Write-Output "Icons resized to 64x64"