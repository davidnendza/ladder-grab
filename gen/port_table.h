#pragma once
// Stub for SWML's generated per-build header (not published). This mod uses no fixed Ghidra
// addresses, so the port table is empty (one inert entry, size 0).
#include <cstdint>
struct PortRange { uint32_t old_rva, size, new_rva; };
inline constexpr uint32_t kPortFromBuild = 0x6ae31989;
inline constexpr uint32_t kPortToBuild = 0x6ae31989;
inline constexpr uint32_t kPortToSize = 0xd8e000;
inline constexpr PortRange kPortRanges[] = {{0, 0, 0}};
