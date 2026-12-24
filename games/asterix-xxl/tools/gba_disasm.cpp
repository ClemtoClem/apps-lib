// gba_disasm — désassemblage ciblé d'une ROM GBA avec engine.disasm (REA).
//
//   g++ -std=c++23 -O2 \
//       -Ilibs/engine/disasm/include -Ilibs/foundation/rea/include \
//       -Ilibs/foundation/core/include -Ilibs/engine/consoles/include \
//       -Ilibs/foundation/archive/include -Ilibs/foundation/dataio/include \
//       -Ilibs/engine/emu/include \
//       tools/gba_disasm.cpp -o /tmp/gba_disasm \
//       build/host/debug/lib/libdisasm.a build/host/debug/lib/libconsoles.a \
//       build/host/debug/lib/librea.a build/host/debug/lib/libarchive.a \
//       build/host/debug/lib/libemu.a build/host/debug/lib/libcore.a -lz -lpthread
//
//   /tmp/gba_disasm rom.gba 0x501d0 0x80 arm
//   /tmp/gba_disasm rom.gba 0x5029c 0x80 arm
//
// L'adresse affichée est l'adresse GBA (0x08000000 + offset du fichier).
#include <disasm/disasm.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char **argv) {
	if (argc < 5) {
		std::fprintf(stderr, "usage: %s rom offset length arm|thumb\n", argv[0]);
		return 2;
	}
	std::ifstream in(argv[1], std::ios::binary);
	std::vector<unsigned char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	const size_t offset = std::strtoul(argv[2], nullptr, 0);
	const size_t length = std::strtoul(argv[3], nullptr, 0);
	const std::string arch = argv[4];
	const rea::Arch a = arch == "thumb" ? rea::Arch::Thumb : rea::Arch::Arm;
	for (const rea::Line &line : rea::Disassemble(data.data() + offset, length, 0x08000000ull + offset, a))
		std::printf("%08llx: %-10s %s\n", static_cast<unsigned long long>(line.address), line.mnemonic.c_str(), line.operands.c_str());
	return 0;
}
