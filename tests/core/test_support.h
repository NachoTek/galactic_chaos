// Minimal test harness shared by the core tests. No test framework dependency.
#pragma once

#include <cmath>
#include <cstdio>

namespace gctest {

inline int g_checks = 0;
inline int g_failures = 0;

inline void checkImpl(bool condition, const char *expr, const char *file, int line)
{
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", file, line, expr);
    }
}

inline int report(const char *name)
{
    if (g_failures == 0) {
        std::printf("%s: %d checks passed\n", name, g_checks);
        return 0;
    }
    std::fprintf(stderr, "%s: %d/%d checks FAILED\n", name, g_failures, g_checks);
    return 1;
}

} // namespace gctest

#define CHECK(cond) ::gctest::checkImpl((cond), #cond, __FILE__, __LINE__)

#define CHECK_NEAR(a, b, tol)                                                                                          \
    ::gctest::checkImpl(std::fabs((a) - (b)) <= (tol), #a " ~= " #b, __FILE__, __LINE__)
