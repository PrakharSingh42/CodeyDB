#include <unistd.h>
#include "test.h"

int main() {
    int failed = 0;
    for (const auto& test : Tests()) {
        codeydb::FaultInjector::writes_left = -1;
        try {
            test.run();
            std::cout << "PASS " << test.name << "\n";
        } catch (const std::exception& e) {
            std::cout << "FAIL " << test.name << ": " << e.what() << "\n";
            failed++;
        } catch (const codeydb::SimulatedCrash&) {
            std::cout << "FAIL " << test.name << ": unexpected simulated crash\n";
            failed++;
        }
    }
    std::cout << Tests().size() - failed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
