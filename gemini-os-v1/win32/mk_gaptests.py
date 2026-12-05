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

# SYSTEST — system() through busybox sh (pipe proves real shell semantics)
build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf", "system"]),
    ("kernel32.dll", ["ExitProcess"]),
]
build_pe.build('win32/systest.bin', 'posix/SYSTEST.EXE', 3)

# ERRECHO — stderr/stdout marker child for ERRTEST
build_pe.IMPORTS = [
    ("kernel32.dll", ["GetStdHandle", "WriteFile", "ExitProcess"]),
]
build_pe.build('win32/errecho.bin', 'posix/ERRECHO.EXE', 3)

# ERRTEST — stderr grafting: child writes distinct markers to stdout and
# stderr, parent captures them through two separate pipes (3-fd graft).
build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf"]),
    ("kernel32.dll", [
        "CreatePipe", "CreateProcessA", "WaitForSingleObject",
        "CloseHandle", "ReadFile", "ExitProcess",
    ]),
]
build_pe.build('win32/errtest3.bin', 'posix/ERRTEST.EXE', 3)

# DLGTEST — comdlg32 GetOpenFileNameA picker, driven via QMP input injection
build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf"]),
    ("comdlg32.dll", ["GetOpenFileNameA"]),
    ("kernel32.dll", ["ExitProcess"]),
]
build_pe.build('win32/dlgtest.bin', 'posix/DLGTEST.EXE', 3)
