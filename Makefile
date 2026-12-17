TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
PROJDIR   := $(shell pwd)
INTDIR    := $(PROJDIR)/build
OUTPUT    := SorbilitySaveFTP.pkg

# Compiler & Linker Flags
CC        := clang++
LD        := ld.lld
CFLAGS    := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -I"$(TOOLCHAIN)/include" -I"$(TOOLCHAIN)/include/c++/v1" -O2
LDFLAGS   := -m elf_x86_64 -pie --script "$(TOOLCHAIN)/link.x" --eh-frame-hdr -L"$(TOOLCHAIN)/lib" \
             -lkernel -lc -lc++ -lSceLibcInternal -lSceVideoOut -lScePad -lSceUserService -lSceSysmodule -lSceNet

SRC       := main.cpp
OBJ       := $(INTDIR)/main.o

all: $(OUTPUT)

$(INTDIR):
	mkdir -p $(INTDIR)

$(OBJ): $(SRC) | $(INTDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(INTDIR)/eboot.elf: $(OBJ)
	$(LD) "$(TOOLCHAIN)/lib/crt1.o" $< -o $@ $(LDFLAGS)

eboot.bin: $(INTDIR)/eboot.elf
eboot.bin: $(INTDIR)/eboot.elf
	"$(TOOLCHAIN)/bin/windows/create-fself.exe" -in=$< -out=$@ --paid 0x3800000000000011

project.gp4: eboot.bin
	"$(TOOLCHAIN)/bin/windows/PkgTool.Core.exe" gp4_proj_create --volume_type pkg_ps4_app --content_id IV0000-BREW00001_00-SORBILITYSAVEFTP --passcode 00000000000000000000000000000000 project.gp4
	"$(TOOLCHAIN)/bin/windows/PkgTool.Core.exe" gp4_file_add eboot.bin eboot.bin project.gp4
	"$(TOOLCHAIN)/bin/windows/PkgTool.Core.exe" gp4_file_add sce_sys/param.sfo sce_sys/param.sfo project.gp4
	"$(TOOLCHAIN)/bin/windows/PkgTool.Core.exe" gp4_file_add sce_sys/icon0.png sce_sys/icon0.png project.gp4

$(OUTPUT): project.gp4
	"$(TOOLCHAIN)/bin/windows/PkgTool.Core.exe" pkg_build project.gp4 .

clean:
	rm -rf $(INTDIR) eboot.bin project.gp4 $(OUTPUT)
