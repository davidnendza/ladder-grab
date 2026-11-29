#pragma once
// Stub for SWML's generated signature header (not published): no signatures; every entry is inert.
#include <cstdint>
struct SigSpan { uint32_t off, len; };
struct SigFunc { uint32_t len; uint8_t prefix[16]; uint16_t prefix_mask; uint64_t hash; uint32_t span_first, span_count, equals, rank; };
struct SigRange { uint32_t old_rva, size, kind, a, b; int32_t c; };
struct SigWindow { uint32_t first, len; };
inline constexpr uint32_t kSigBuild = 0x6ae31989;
inline constexpr SigSpan kSigSpans[] = {{0, 0}};
inline constexpr SigFunc kSigFuncs[] = {{0, {}, 0, 0, 0, 0, 1, 0}};
inline constexpr SigRange kSigRanges[] = {{0, 0, 0, 0, 0, 0}};
inline constexpr SigRange kSigNative[] = {{0, 0, 0, 0, 0, 0}};
inline constexpr SigWindow kSigWindows[] = {{0, 0}};
inline constexpr uint16_t kSigWindowBytes[] = {0};
