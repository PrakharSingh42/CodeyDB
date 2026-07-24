#include "test_runner.h"

// Forward declarations
void register_btree_tests(TestRunner& runner);
//void register_engine_tests(TestRunner& runner);
//void register_parser_tests(TestRunner& runner);

int main() {
    TestRunner runner;
    
    std::cout << "🧪 PrakharDB Test Suite\n";
    std::cout << "Testing core components...\n";
    
    register_btree_tests(runner);
    //register_engine_tests(runner);
    //register_parser_tests(runner);
    
    runner.run_all();
    
    // Clean up test files
    system("rm -f test_*.idx test_*.dat");
    
    return 0;
}