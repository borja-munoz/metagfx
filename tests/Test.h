// ============================================================================
// tests/Test.h
// Minimal test registration and checks
// ============================================================================
#pragma once

#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace metagfx::test {

struct TestCase {
    std::string name;
    std::function<void()> run;
};

inline std::vector<TestCase>& Tests() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& FailureCount() {
    static int count = 0;
    return count;
}

struct Registration {
    Registration(const char* name, std::function<void()> run) { Tests().push_back({ name, std::move(run) }); }
};

inline void Check(bool passed, const char* expression, const char* file, int line) {
    if (passed) return;
    // A broken loop would otherwise print thousands of lines
    if (++FailureCount() <= 20) {
        std::cerr << file << ":" << line << ": failed: " << expression << "\n";
    }
}

} // namespace metagfx::test

#define TEST(name)                                                              \
    static void name();                                                         \
    static const metagfx::test::Registration name##Registration(#name, name);   \
    static void name()

#define CHECK(expression) metagfx::test::Check((expression), #expression, __FILE__, __LINE__)
