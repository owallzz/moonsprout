#pragma once
// The number that tells two J3D materials apart when the game sorts what it draws (mDiffFlag).
//
// It is the material's address / 16. The top two bits of mDiffFlag are flags (animated, never merged),
// and on the GameCube the shift leaves them clear. A 64-bit address can set them, and then
// J3DMaterial::change() skips the material: models that share it, such as the red and the blue Onion,
// were all drawn with the colors of one of them, in about one run in four. Only drawing uses it.

#include <cstdint>

constexpr uint32_t kP2MaterialFlagBits = 0xC0000000;

constexpr uint32_t p2_material_id(uintptr_t address)
{
	// Two bits below the flags stay free too, for the material's index that some loaders add.
	return (uint32_t)(address >> 4) & 0x0FFFFFFF;
}

inline uint32_t p2_material_id(const void* address) { return p2_material_id((uintptr_t)address); }
