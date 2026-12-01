import sys
sys.path.insert(0, 'win32')
import build_pe

# CPTEST.EXE — CreateProcessA + WaitForSingleObject + GetExitCodeProcess test
build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf"]),
    ("kernel32.dll", [
        "CreateProcessA", "WaitForSingleObject", "GetExitCodeProcess",
        "CloseHandle", "GetLastError", "ExitProcess",
    ]),
]
build_pe.build('win32/cproctest.bin', 'posix/CPTEST.EXE', 3)
