# Initial Inventory

## Primary executable

- Path: `Alien Nations/Bin/AN.exe`
- Format: PE32 Windows GUI executable, Intel i386
- Size: 745,472 bytes
- SHA-256: `d58e6b895944915cd6f8ced82f70f7c516f07ac92d567b369afe4982b6d5e060`
- Sections: 4

## Related runtime files

- `Alien Nations/Bin/goggame-1207658717.dll`
- `Alien Nations/Bin/libogg-0.dll`
- `Alien Nations/Bin/libvorbis-0.dll`
- `Alien Nations/Bin/libvorbisfile-3.dll`
- `Alien Nations/Data/dv.gd`
- `Alien Nations/Data/mainmenu.gd`
- `Alien Nations/Data/*.gdb`, `*.mdb`, `*.dvm`, `*.os`, `*.dvf`

The initial Ghidra project imports only `AN.exe`. DLLs and data files should be
added as separate programs or examined with format-specific tooling only when
the analysis requires them.
