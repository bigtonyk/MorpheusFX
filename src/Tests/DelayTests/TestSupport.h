#pragma once

#include <cmath>
#include <iostream>

/// Number of failed CHECK()s across the whole test binary.
extern int g_testFailures;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " \
                      << #cond << std::endl;                            \
            ++g_testFailures;                                           \
        }                                                               \
    } while (0)

#define CHECK_NEAR(actual, expected, tolerance)                         \
    do {                                                                \
        const double actualValue_ = static_cast<double>(actual);        \
        const double expectedValue_ = static_cast<double>(expected);    \
        const double tolerance_ = static_cast<double>(tolerance);       \
        if (!(std::abs(actualValue_ - expectedValue_) <= tolerance_)) { \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " \
                      << #actual << " = " << actualValue_               \
                      << ", expected " << expectedValue_                \
                      << " +/- " << tolerance_ << std::endl;            \
            ++g_testFailures;                                           \
        }                                                               \
    } while (0)
