import sys
sys.path.insert(0, 'win32')
import build_pe

build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf"]),
    ("kernel32.dll", ["CreateThread", "ExitThread", "Sleep",
                      "InterlockedIncrement", "ExitProcess",
                      "WaitForSingleObject", "CreateMutexA",
                      "ReleaseMutex"]),
]
build_pe.build(sys.argv[1], sys.argv[2], 3)   # CUI subsystem
