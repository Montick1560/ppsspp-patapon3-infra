#pragma once
#include <cstring>
#include <cstdint>
extern uint32_t PSP_MEM_SIZE;
template <class T> T psp_mem_read(uint8_t *ram, uint32_t addr) {
	T v{};
	addr &= 0x07ffffff;
	if (addr + sizeof(T) <= PSP_MEM_SIZE)
		memcpy(&v, ram + addr, sizeof(T));
	return v;
}
template <class T> void psp_mem_write(uint8_t *ram, uint32_t addr, T v) {
	addr &= 0x07ffffff;
	if (addr + sizeof(T) <= PSP_MEM_SIZE)
		memcpy(ram + addr, &v, sizeof(T));
}
