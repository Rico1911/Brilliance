// exl3i_no_card.h -- Brilliance: the exl3i device tests' no-card skip. With no card visible
// (HIP_VISIBLE_DEVICES=-1, or a machine without one) a device test returns 77, which its ctest entry's
// SKIP_RETURN_CODE reports as skipped rather than failed, as the tree's *_card device tests do
// (tests/sconv_device_test.cpp). With a card visible it does nothing and the test runs as before.
#pragma once
#include <hip/hip_runtime.h>
#include <cstdio>

static inline bool exl3i_no_card() {
    int n = 0;
    if (hipGetDeviceCount(&n) == hipSuccess && n > 0) return false;
    std::printf("no card visible: skipped\n");
    return true;
}
