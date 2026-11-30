# Convert BMP files to C arrays for embedding in the OS
function Convert-BmpToCArray {
    param([string]$inputPath, [string]$varName)

    $bytes = [System.IO.File]::ReadAllBytes($inputPath)
    $output = "static const uint8_t " + $varName + "[] = {`n"
    
    for ($i = 0; $i -lt $bytes.Length; $i++) {
        if ($i % 12 -eq 0) {
            $output += "    "
        }
        $hexByte = "0x" + ("{0:X2}" -f $bytes[$i])
        $output += $hexByte
        if ($i -lt $bytes.Length - 1) {
            $output += ", "
        }
        if (($i + 1) % 12 -eq 0) {
            $output += "`n"
        }
    }
    
    $output += "`n};`n"
    return $output
}

# Convert all three icons
$cArray1 = Convert-BmpToCArray "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\filesystem_icon_80.bmp" "filesystem_icon_data"
$cArray2 = Convert-BmpToCArray "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\texteditor_icon_80.bmp" "texteditor_icon_data"
$cArray3 = Convert-BmpToCArray "C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\calculator_icon_80.bmp" "calculator_icon_data"

# Write to a header file
$headerContent = "// Icon data for desktop icons`n"
$headerContent += "// Auto-generated from PNG logos`n`n"
$headerContent += "#ifndef ICON_DATA_H`n"
$headerContent += "#define ICON_DATA_H`n`n"
$headerContent += "#include <stdint.h>`n`n"
$headerContent += $cArray1
$headerContent += "`n"
$headerContent += $cArray2
$headerContent += "`n"
$headerContent += $cArray3
$headerContent += "`n"
$headerContent += "#endif // ICON_DATA_H`n"

[System.IO.File]::WriteAllText("C:\Users\PAWAN SRIVASTAVA\Desktop\Gemini_OS_Workspace\gemini-os-v1\icon_data.h", $headerContent)

Write-Output "Generated icon_data.h"