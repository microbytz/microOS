Add-Type -AssemblyName System.Drawing

# Function to resize image to icon size with proper 32-bit BMP format
function Resize-Image {
    param([string]$inputPath, [string]$outputPath, [int]$width, [int]$height)
    
    $original = [System.Drawing.Image]::FromFile($inputPath)
    $bmp = New-Object System.Drawing.Bitmap($width, $height, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    
    $graphics = [System.Drawing.Graphics]::FromImage($bmp)
    $graphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $graphics.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $graphics.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $graphics.DrawImage($original, 0, 0, $width, $height)
    
    # Save as 32-bit BMP with proper alpha channel
    $bmp.Save($outputPath, [System.Drawing.Imaging.ImageFormat]::Bmp)
    
    $graphics.Dispose()
    $bmp.Dispose()
    $original.Dispose()
}

# Resize all icons to 80x80 with proper 32-bit format
Resize-Image "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\filesystem_icon.bmp" `
             "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\filesystem_icon_80.bmp" 80 80

Resize-Image "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\texteditor_icon.bmp" `
             "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\texteditor_icon_80.bmp" 80 80

Resize-Image "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\calculator_icon.bmp" `
             "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\calculator_icon_80.bmp" 80 80

Write-Output "Icons resized to 80x80 with 32-bit format"