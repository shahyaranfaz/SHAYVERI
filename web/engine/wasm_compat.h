// Force-included into every engine file of the browser build.
//
// WebAssembly has no PEXT. The engine only uses it to index the sliding-attack
// tables, so a plain software version keeps src/ unchanged. Magic multipliers
// were about 7% faster overall, which is not worth a table of them here.

#ifndef SHAYVERI_WASM_COMPAT_H
#define SHAYVERI_WASM_COMPAT_H

#ifdef __cplusplus
#include <cstdint>

static inline std::uint64_t _pext_u64(std::uint64_t source, std::uint64_t mask) {
    std::uint64_t result = 0;
    for (std::uint64_t bit = 1; mask != 0; bit <<= 1) {
        if (source & mask & (0 - mask)) result |= bit;
        mask &= mask - 1;
    }
    return result;
}
#endif

#endif // SHAYVERI_WASM_COMPAT_H
