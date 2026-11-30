include ../../py/mkenv.mk

# qstr definitions (must come before including py.mk)
QSTR_DEFS = qstrdefsport.h

MICROPY_ROM_TEXT_COMPRESSION ?= 1

# include py core make definitions
include $(TOP)/py/py.mk

# Repo root (ports/gemini -> gemini-os-v1) and our libc
ROOT = ../../../..
LIBC = $(ROOT)/libc
CRT = $(ROOT)/posix_build

INC += -I.
INC += -I$(TOP)
INC += -I$(BUILD)
INC += -I$(LIBC)

CFLAGS += $(INC) -Wall -std=gnu99 \
	-m32 -ffreestanding -nostdlib -fno-builtin -fno-stack-protector \
	-fno-stack-check -mno-stack-arg-probe \
	-U_WIN32 -UWIN32 -U__WIN32 -U__WIN32__ \
	-ffunction-sections -fdata-sections $(COPT)
CFLAGS += -Os -DNDEBUG

SRC_C = \
	main.c \
	shared/readline/readline.c \
	shared/runtime/pyexec.c \
	shared/runtime/stdout_helpers.c \

SRC_QSTR += main.c shared/readline/readline.c shared/runtime/pyexec.c

OBJ += $(PY_CORE_O)
OBJ += $(addprefix $(BUILD)/, $(SRC_C:.c=.o))

LIBC_OBJ = $(CRT)/libc.o $(CRT)/setjmp.o

all: $(ROOT)/posix/MPY.ELF

$(ROOT)/posix/MPY.ELF: $(OBJ)
	$(ECHO) "LINK $@"
	$(Q)ld -m i386pe --image-base 0 -T $(ROOT)/tools/posix.ld \
		$(CRT)/crt0.o $(LIBC_OBJ) $(OBJ) -o $(BUILD)/mpy.tmp.exe
	$(Q)$(OBJCOPY) -O elf32-i386 $(BUILD)/mpy.tmp.exe $@

include $(TOP)/py/mkrules.mk
