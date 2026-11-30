// dna.c — Gemini OS DotNetAnywhere driver (.NET CIL interpreter).
//   dna                 -> usage
//   dna app.exe [args]  -> run a compiled C# program (.NET assembly)
// corlib.dll resolves from cwd, /APPS, then /APPDATA (see CLIFile.c).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Compat.h"
#include "Sys.h"
#include "CLIFile.h"
#include "MetaData.h"
#include "Type.h"
#include "Heap.h"
#include "Finalizer.h"
#include "JIT.h"
#include "System.Net.Sockets.Socket.h"

static void usage(void) {
	printf("DotNetAnywhere — .NET runtime\n");
	printf("Usage: dna <file.exe> [args]\n");
	printf("  runs a compiled .NET/C# assembly (compiled against corlib)\n");
}

int main(int argc, char **argv) {
	if (argc < 2) {
		usage();
		return 1;
	}

	JIT_Execute_Init();
	MetaData_Init();
	Type_Init();
	Heap_Init();
	Finalizer_Init();
	Socket_Init();

	tCLIFile *pCLIFile = CLIFile_Load(argv[1]);
	int ret = CLIFile_Execute(pCLIFile, argc - 1, argv + 1);
	return ret;
}
