#pragma once

// A tiny dependency-free test harness shared by the test executables.
// C++17 inline variables let the counters live in a header without ODR trouble.

#include <iostream>

inline int g_checks   = 0;
inline int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::cerr << "  FAIL: " #cond                                        \
                      << "  (" << __FILE__ << ":" << __LINE__ << ")\n";          \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        ++g_checks;                                                              \
        const auto va_ = (a);                                                    \
        const auto vb_ = (b);                                                    \
        if (!(va_ == vb_)) {                                                     \
            ++g_failures;                                                        \
            std::cerr << "  FAIL: " #a " == " #b "  (" << va_ << " vs " << vb_   \
                      << ")  (" << __FILE__ << ":" << __LINE__ << ")\n";         \
        }                                                                        \
    } while (0)

// Run one named test, printing [ ok ] / [FAIL] based on whether it added failures.
inline void run(const char* name, void (*fn)()) {
    const int before = g_failures;
    fn();
    std::cout << (g_failures == before ? "[ ok ] " : "[FAIL] ") << name << "\n";
}

// Print the summary line and return a process exit code (0 = all passed).
inline int summarize() {
    std::cout << "\n" << (g_checks - g_failures) << "/" << g_checks << " checks passed";
    if (g_failures == 0) {
        std::cout << "  -- all good.\n";
        return 0;
    }
    std::cout << "  -- " << g_failures << " FAILED.\n";
    return 1;
}
