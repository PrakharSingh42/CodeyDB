#include <iostream>
#include <string>
#include "engine.h"
#include "parser.h"

using namespace PrakharDB;

int main() {
    std::cout << "╔══════════════════════════════════════╗\n";
    std::cout << "║        PrakharDB v1.0                ║\n";
    std::cout << "║   Simple Database Engine             ║\n";
    std::cout << "╚══════════════════════════════════════╝\n\n";
    std::cout << "Commands:\n";
    std::cout << "  CREATE TABLE name (col1 TYPE, col2 TYPE, ...);\n";
    std::cout << "  INSERT INTO name VALUES (val1, val2, ...);\n";
    std::cout << "  SELECT * FROM name [WHERE col = value];\n";
    std::cout << "  DELETE FROM name WHERE col = value;\n";
    std::cout << "  EXIT;\n\n";
    
    Engine engine;
    std::string input;
    
    while (true) {
        std::cout << "prakhardb> ";
        std::getline(std::cin, input);
        
        if (input.empty()) continue;
        
        // Remove trailing semicolon if present
        if (input.back() == ';') {
            input.pop_back();
        }
        
        // Parse query
        Query query = Parser::Parse(input);
        
        if (query.type == QueryType::EXIT) {
            std::cout << "Goodbye!\n";
            break;
        }
        
        if (query.type == QueryType::UNKNOWN) {
            std::cout << "Error: Invalid SQL syntax\n";
            continue;
        }
        
        // Execute query
        QueryResult result = engine.Execute(query);
        
        if (!result.success) {
            std::cout << "Error: " << result.error_message << "\n";
            continue;
        }
        
        // Display results
        if (query.type == QueryType::SELECT) {
            // Print column headers
            if (!result.column_names.empty()) {
                for (size_t i = 0; i < result.column_names.size(); i++) {
                    std::cout << result.column_names[i];
                    if (i < result.column_names.size() - 1) {
                        std::cout << " | ";
                    }
                }
                std::cout << "\n";
                std::cout << std::string(50, '-') << "\n";
            }
            
            // Print rows
            for (const auto& row : result.rows) {
                for (size_t i = 0; i < row.size(); i++) {
                    std::cout << row[i];
                    if (i < row.size() - 1) {
                        std::cout << " | ";
                    }
                }
                std::cout << "\n";
            }
            
            std::cout << "(" << result.rows.size() << " row(s))\n";
        } else {
            std::cout << "Query OK, " << result.rows_affected << " row(s) affected\n";
        }
    }
    
    return 0;
}