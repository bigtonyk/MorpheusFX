#pragma once

#include <cstddef>

namespace test {

/// Start counting global operator new calls.
void beginAllocationProbe();

/// Stop counting and return the number of allocations seen since the probe
/// started. Any allocation inside the region counts, so keep the region tiny.
std::size_t endAllocationProbe();

} // namespace test
