# Nim programs on Gemini OS

Place standalone Nim programs in this directory. Run
`python tools/build_nim.py` from the Gemini OS project root to produce
`posix/<NAME>.ELF`. The normal `build.bat` runs this step before packaging
the programs into `/APPS`.

The script expects Nim 2.4.2 in `../nim/nim-2.4.2` relative to the project
root, or an installation specified by the `NIM_HOME` environment variable.
It also requires the project's MinGW GCC, binutils and NASM on PATH.
The compiler runs on the host and generates C for 32-bit Gemini executables.

Run `run.bat` and enter `run NIMTEST.ELF` in the terminal to try the example.
After a normal OS build, `python tools/test_nim_boot.py` runs the smoke test
in a disposable headless QEMU image. Set `QEMU` to the QEMU executable path
if it is installed outside the default Windows location.

The runtime currently supports single-threaded programs. The local TLS shim
provides one instance per descriptor per process. File offsets are limited
to the 32-bit range supported by Gemini's libc.
