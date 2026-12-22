#pragma once
#include <cstdint>
struct recomp_context {
	uint32_t r[32]{};
};
using HleFunc = void (*)(uint8_t *, recomp_context *);
void psp_hle_register(const char *, HleFunc);
uint8_t *stage_slot(uint32_t);
uint32_t psp_alloc_kernel_memory(uint32_t);

#include <cstdlib>
constexpr int SCE_OK = 0;
