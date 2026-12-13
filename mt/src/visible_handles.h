#pragma once
#include <cstdint>
#include <cstddef>
#include <algorithm>
#include <vector>

namespace mts {
// A slot can be reused between updates. Compare the complete identifier,
// including its generation. Neither input array is mutated.
inline void added_visible_handles(const uint32_t* old_data, size_t old_size,
                                  const std::vector<uint32_t>& now,
                                  std::vector<uint32_t>& added) {
    added.clear();
    if (!old_data || !old_size) { added=now; return; }
    std::vector<uint32_t> sorted;
    if (!std::is_sorted(old_data, old_data+old_size)) {
        sorted.assign(old_data,old_data+old_size);
        std::sort(sorted.begin(),sorted.end());
        old_data=sorted.data();
    }
    size_t pos=0;
    for (uint32_t h:now) {
        while (pos<old_size && old_data[pos]<h) ++pos;
        if (pos==old_size || old_data[pos]!=h) added.push_back(h);
    }
}
} // namespace mts
