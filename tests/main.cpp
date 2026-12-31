#include "Test.h"

// Runs every test, or only those whose name contains the first argument
int main(int argc, char** argv) {
    using namespace metagfx::test;
    const std::string filter = argc > 1 ? argv[1] : "";

    int run = 0, failed = 0;
    for (const TestCase& test : Tests()) {
        if (test.name.find(filter) == std::string::npos) continue;
        const int before = FailureCount();
        test.run();
        const int failures = FailureCount() - before;
        std::cout << (failures ? "FAIL " : "ok   ") << test.name;
        if (failures) std::cout << " (" << failures << " checks)";
        std::cout << "\n";
        ++run;
        failed += failures > 0;
    }

    std::cout << run - failed << " of " << run << " tests passed\n";
    return failed || run == 0 ? 1 : 0;
}
