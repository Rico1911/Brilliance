/* Pure geometric checkpoint retention, shared by PrefixCache and Scheduler.
 * It has no KVManager, device or PrefixCache dependencies. */
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rad {

inline void geometric_checkpoint_select(int64_t interval, const std::vector<int64_t>& pos,
                                        std::vector<int64_t>* keep) {
    keep->clear();
    if (pos.empty()) return;
    const int64_t tip = pos.back();
    std::vector<char> mark(pos.size(), 0);
    mark.back() = 1;                          /* the tip is always kept */
    for (int64_t s = interval > 0 ? interval : 1;; s *= 2) {
        const int64_t b = tip / s;
        for (int64_t j = b > 0 ? b - 1 : 0; j <= b; ++j) {
            const auto it = std::lower_bound(pos.begin(), pos.end(), j * s);
            if (it != pos.end() && *it < (j + 1) * s) mark[(std::size_t)(it - pos.begin())] = 1;
        }
        /* At this scale every position is in bucket 0, and so at every larger one. */
        if (b == 0 || s > INT64_MAX / 4) break;
    }
    for (std::size_t i = 0; i < pos.size(); ++i) if (mark[i]) keep->push_back(pos[i]);
}

}  // namespace rad
