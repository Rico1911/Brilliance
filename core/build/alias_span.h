/* Checked row-to-byte alias span; no arithmetic before bounds validation. */
#pragma once
#include <cstdint>

namespace rad {
inline bool alias_byte_span(int64_t base_rows, int64_t base_bytes,
                            int64_t row_off, int64_t alias_bytes,
                            int64_t* byte_off) {
    if (!byte_off || base_rows <= 0 || base_bytes <= 0 ||
        base_bytes % base_rows != 0 || row_off < 0 ||
        row_off > base_rows || alias_bytes < 0) return false;
    // row_off <= base_rows and exact division prove this product <= base_bytes.
    const int64_t off = row_off * (base_bytes / base_rows);
    if (alias_bytes > base_bytes - off) return false;
    *byte_off = off;
    return true;
}
}
