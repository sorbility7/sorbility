# Sorbility Save & FTP Manager (PS4 Homebrew)

A fast, all-in-one **PS4 Save Manager, Background FTP Server, and Root File Explorer** built with the OpenOrbis PS4 Toolchain.

## Features
- **USB & External Storage Save Manager:** Back up and restore individual game saves or `ALL SAVES` between internal PS4 storage (`/user/home/<UserID>/savedata`) and external drives (`USB0`, `USB1`, `EXT0`) using non-freezing background transfers with live progress bars.
- **Game Metadata & Cover Art:** Automatically parses `param.sfo` for real game titles, loads `icon0.png` cover thumbnails, displays exact save sizes (`KB` / `MB` / `GB`), and shows live free storage space.
- **Built-in PS4 File Explorer:** Browse the full PS4 root filesystem (`/`, `/user`, `/mnt/usb0`, `/data`) with fast hold-to-scroll navigation, copy/paste across internal storage and USB, and safe `[R2]` delete confirmation prompts.
- **Multi-Threaded FTP Server (Port `2121`):** Connect wirelessly from PC (FileZilla, WinSCP) or mobile (CX File Explorer, Solid Explorer, AndFTP) using Anonymous login and Passive (`PASV`) mode.
- **Broad Firmware Compatibility:** Runs on all jailbroken PS4 firmwares (**5.05 – 11.00+**) with GoldHEN or HEN enabled.

## Controller Controls

### Main Dashboard & Save Manager

| Button | Action |
| :--- | :--- |
| **D-Pad Left / Right** | Switch focus between **Action Cards** (Left) and **Game Saves** (Right) |
| **D-Pad Up / Down** | Navigate items (hold to scroll rapidly) |
| **X (Cross)** | Confirm action or select highlighted save target |
| **L1 / R1** | Toggle right panel between **Internal PS4 Saves** and **USB Backup Saves** |
| **R2** | Delete highlighted save (with confirmation prompt) |
| **OPTIONS** | Open / Exit the **PS4 File Explorer** |

### PS4 File Explorer

| Button | Action |
| :--- | :--- |
| **D-Pad Up / Down** | Scroll files and folders (hold to scroll rapidly) |
| **X (Cross)** | Open selected folder |
| **O (Circle)** | Go to parent folder (or exit File Explorer when at `/`) |
| **Square** | Copy selected file or folder to clipboard |
| **Triangle** | Paste clipboard item into current directory |
| **R2** | Delete selected file or folder (with confirmation prompt) |
| **L2 / OPTIONS** | Return to main dashboard |

## Installation
1. Download **`IV0000-BREW00001_00-SORBILITYSAVEFTP.pkg`** from the [Releases](../../releases) page.
2. Copy the `.pkg` file to the root of a FAT32 or exFAT USB drive.
3. Enable GoldHEN / HEN on your PS4, open **GoldHEN -> Package Installer**, and install the package.

## Building from Source
Requires **OpenOrbis PS4 Toolchain**, **LLVM/Clang**, **.NET SDK**, and **`libjbc`**:
```bash
"\(LLVM_BIN/clang.exe" --target=x86_64-pc-freebsd12-elf -fPIC -I"\)OO_PS4_TOOLCHAIN/include" -Ilibjbc -O2 -c libjbc/jailbreak.c -o build/jbc_jailbreak.o
"\(LLVM_BIN/clang.exe" --target=x86_64-pc-freebsd12-elf -fPIC -I"\)OO_PS4_TOOLCHAIN/include" -Ilibjbc -O2 -c libjbc/kernelrw.c -o build/jbc_kernelrw.o
"\(LLVM_BIN/clang.exe" --target=x86_64-pc-freebsd12-elf -fPIC -I"\)OO_PS4_TOOLCHAIN/include" -Ilibjbc -O2 -c libjbc/utils.c -o build/jbc_utils.o
"\(LLVM_BIN/clang++.exe" --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -DGRAPHICS_USES_FONT -I"\)OO_PS4_TOOLCHAIN/include" -I"\(OO_PS4_TOOLCHAIN/include/c++/v1" -I"\)OO_PS4_TOOLCHAIN/include/freetype2" -Ilibjbc -I. -O2 -c graphics.cpp -o build/graphics.o
"\(LLVM_BIN/clang++.exe" --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -DGRAPHICS_USES_FONT -I"\)OO_PS4_TOOLCHAIN/include" -I"\(OO_PS4_TOOLCHAIN/include/c++/v1" -I"\)OO_PS4_TOOLCHAIN/include/freetype2" -Ilibjbc -I. -O2 -c main.cpp -o build/main.o
"\$LLVM_BIN/ld.lld.exe" -m elf_x86_64 -pie --script "\$OO_PS4_TOOLCHAIN/link.x" --eh-frame-hdr -L"\(OO_PS4_TOOLCHAIN/lib" "\)OO_PS4_TOOLCHAIN/lib/crt1.o" build/main.o build/graphics.o build/jbc_jailbreak.o build/jbc_kernelrw.o build/jbc_utils.o -o build/eboot.elf -lkernel -lc -lc++ -lSceLibcInternal -lSceVideoOut -lScePad -lSceUserService -lSceSysmodule -lSceNet -lSceNetCtl -lSceFreeType
"\$OO_PS4_TOOLCHAIN/bin/windows/create-fself.exe" -in=build/eboot.elf -eboot=eboot.bin --paid 0x3800000000000011 --ptype fake
"\$OO_PS4_TOOLCHAIN/bin/windows/PkgTool.Core.exe" pkg_build project.gp4 .
```
