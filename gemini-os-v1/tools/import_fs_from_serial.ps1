param(
    [string]$SerialLog = "serial.log",
    [string]$OutC = "fs_snapshot.c"
)

if (!(Test-Path $SerialLog)) {
    Write-Error "Serial log file not found: $SerialLog"
    exit 1
}

$content = Get-Content -Raw -ErrorAction Stop $SerialLog
$start = $content.IndexOf("FS_EXPORT_V1")
if ($start -lt 0) {
    Write-Host "No FS export found in $SerialLog"
    exit 0
}
$end = $content.IndexOf("END_EXPORT", $start)
if ($end -lt 0) {
    Write-Error "Found FS_EXPORT_V1 but not END_EXPORT"
    exit 1
}
$block = $content.Substring($start, $end - $start)
$lines = $block -split "\r?\n"

$files = @()
$current = $null
foreach ($line in $lines) {
    if ($line -match "^FILE:(.+):([0-9]+)$") {
        $path = $matches[1]
        $size = [int]$matches[2]
        $current = @{ Path = $path; Size = $size; Hex = "" }
        $files += $current
        continue
    }
    if ($line -match "^DATAHEX:(.*)$") {
        if ($current -ne $null) {
            $current.Hex += $matches[1]
        }
    }
}

if ($files.Count -eq 0) {
    Write-Host "No files parsed from export"
    exit 0
}

# Ensure output dir for binaries
$binDir = "persisted_files"
if (!(Test-Path $binDir)) { New-Item -ItemType Directory -Path $binDir | Out-Null }

# Generate C file
$out = @()
$out += "#include \"fs.h\""
$out += "#include \"util.h\""
$out += "#include <stdint.h>"
$out += ""
$out += "void fs_restore_snapshot(void) {"
$out += "    fs_node_t* root = fs_get_root();"

$count = 0
foreach ($f in $files) {
    $hex = $f.Hex -replace "\s+", ""
    $expectedLen = $f.Size * 2
    if ($hex.Length -lt $expectedLen) {
        Write-Warning "Truncated data for $($f.Path): expected $expectedLen hex chars, got $($hex.Length)"
    }
    # Write binary file for inspection
    $bin = New-Object System.Collections.Generic.List[byte]
    for ($i = 0; $i -lt [Math]::Min($hex.Length, $expectedLen); $i += 2) {
        $b = [Convert]::ToByte($hex.Substring($i,2),16)
        $bin.Add($b)
    }
    $outBinPath = Join-Path $binDir ("file_$count.bin")
    [IO.File]::WriteAllBytes($outBinPath, $bin.ToArray())

    # Build C array name
    $varName = "file_${count}_data"
    $out += "    // Restoring $($f.Path) ($($f.Size) bytes)"

    # Create intermediate directories and find/create nodes by path
    $parts = $f.Path -split '/'
    # skip root (should be C:)
    $curVar = "root"
    for ($pi = 1; $pi -lt $parts.Length - 1; $pi++) {
        $dirname = $parts[$pi]
        $safeDir = $dirname -replace '"','\"'
        $varDir = "dir_${count}_${pi}"
        $out += "    fs_node_t* $varDir = fs_find_child($curVar, \"$safeDir\");"
        $out += "    if (!$varDir) $varDir = fs_create_dir($curVar, \"$safeDir\");"
        $curVar = $varDir
    }
    $filename = $parts[$parts.Length - 1]
    $safeName = $filename -replace '"','\"'

    # Emit array
    $out += "    static const uint8_t $varName[] = {"
    $line = "        "
    for ($bi = 0; $bi -lt $bin.Count; $bi++) {
        $line += ("0x{0:X2}, " -f $bin[$bi])
        if ($bi % 12 -eq 11) { $out += $line; $line = "        " }
    }
    if ($line.Trim() -ne "") { $out += $line }
    $out += "    };"

    $out += "    fs_node_t* f_$count = fs_create_file($curVar, \"$safeName\", $($bin.Count));"
    $out += "    if (f_$count && f_$count->data) {"
    $out += "        for (int i = 0; i < $($bin.Count); i++) f_$count->data[i] = $varName[i];"
    $out += "        f_$count->size = $($bin.Count);"
    $out += "    }"
    $count++
}

$out += "}"

# Write out C file
$OutDir = Split-Path -Parent $OutC
if ($OutDir -eq "") { $OutDir = "." }
$out | Out-File -Encoding ASCII -FilePath $OutC
Write-Host "Generated $OutC with $count files. Binary copies are in $binDir"
Write-Host "You can now rebuild the kernel (run build.bat) to embed the snapshot."
