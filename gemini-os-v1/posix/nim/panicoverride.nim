proc cputs(s: cstring) {.importc: "puts", header: "<stdio.h>", cdecl.}
proc cexit(code: int) {.importc: "exit", header: "<stdlib.h>", cdecl.}

{.push stack_trace: off, profiler: off.}

proc rawoutput(s: string) =
  cputs(s.cstring)

proc panic(s: string) {.noreturn.} =
  rawoutput(s)
  cexit(1)

{.pop.}
