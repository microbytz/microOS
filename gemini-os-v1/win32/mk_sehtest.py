import sys
sys.path.insert(0, 'win32')
import build_pe

build_pe.IMPORTS = [
    ("msvcrt.dll", ["printf"]),
    ("kernel32.dll", ["RaiseException", "ExitProcess"]),
]
build_pe.build(sys.argv[1], sys.argv[2], 3)   # CUI subsystem
