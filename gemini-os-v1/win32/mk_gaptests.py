import sys
sys.path.insert(0, 'win32')
import build_pe

# REGTEST1/2 — registry hive persistence across winebox processes
build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf"]),
    ("advapi32.dll", ["RegCreateKeyExA", "RegSetValueExA", "RegCloseKey"]),
    ("kernel32.dll", ["ExitProcess"]),
]
build_pe.build('win32/regtest1.bin', 'posix/REGTEST1.EXE', 3)

build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf"]),
    ("advapi32.dll", ["RegOpenKeyExA", "RegQueryValueExA", "RegCloseKey"]),
    ("kernel32.dll", ["ExitProcess"]),
]
build_pe.build('win32/regtest2.bin', 'posix/REGTEST2.EXE', 3)

# PIETEST — CreatePipe + CreateProcess STARTF_USESTDHANDLES inheritance
build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf"]),
    ("kernel32.dll", [
        "CreatePipe", "CreateProcessA", "WaitForSingleObject",
        "CloseHandle", "ReadFile", "ExitProcess",
    ]),
]
build_pe.build('win32/pietest.bin', 'posix/PIETEST.EXE', 3)
