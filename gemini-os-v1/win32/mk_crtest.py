import sys
sys.path.insert(0, 'win32')
import build_pe

# CRTEST.EXE — wide-char msvcrt + registry test (see crtest.asm)
build_pe.IMPORTS = [
    ("msvcrt.dll", [
        "_wfopen", "fputws", "fclose", "_waccess", "_wstat64i32",
        "fgetws", "_wgetcwd", "_wfullpath", "wcslen", "printf",
    ]),
    ("advapi32.dll", [
        "RegCreateKeyExW", "RegSetValueExW", "RegQueryValueExW", "RegCloseKey",
    ]),
    ("kernel32.dll", ["ExitProcess"]),
]
build_pe.build('win32/crtest.bin', 'posix/CRTEST.EXE', 3)
