import sys, time, os
sys.path.insert(0, r'C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/tools')
import qemu_drive as qd

# connect check
try:
    qd.mon('info status')
    print('qemu alive')
except OSError as e:
    print('qemu dead:', e); sys.exit(1)

# open terminal (boot long since finished)
qd.click(118, 722)
time.sleep(2.0)
qd.type_line('run PYTHON.ELF')
time.sleep(6)
qd.dump('py_01_repl')
print('repl launched, probe screenshot taken')
