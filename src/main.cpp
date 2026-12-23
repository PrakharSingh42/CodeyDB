#include <algorithm>
#include <iostream>
#include <string>
#include "common.h"
#include "engine.h"

using namespace codeydb;

// One JSON object per input line, for programs such as the explorer
static std::string Reply(Engine& engine, const std::string& line) {
    std::string out;
    auto list = [](const std::vector<std::string>& items) {
        std::string s = "[";
        for (size_t i = 0; i < items.size(); i++) s += (i ? "," : "") + JsonString(items[i]);
        return s + "]";
    };
    try {
        if (line.rfind(".state", 0) == 0) {
            std::string table = line.size() > 7 ? line.substr(7) : "";
            return "{\"ok\":true,\"state\":" + engine.StateJson(table) + "}";
        }
        QueryResult r = !line.empty() && line[0] == '.' ? engine.Inspect(line) : engine.Execute(line);
        out = "{\"ok\":true,\"message\":" + JsonString(r.message) + ",\"columns\":" + list(r.columns) +
              ",\"lines\":" + list(r.lines) + ",\"rows\":[";
        for (size_t i = 0; i < r.rows.size(); i++) out += (i ? "," : "") + list(r.rows[i]);
        out += "]}";
    } catch (const DbError& e) {
        out = "{\"ok\":false,\"error\":" + JsonString(e.what()) + "}";
    }
    return out;
}

static void Print(const QueryResult& r) {
    for (const auto& line : r.lines) std::cout << line << "\n";
    if (!r.columns.empty()) {
        for (size_t i = 0; i < r.columns.size(); i++) std::cout << (i ? " | " : "") << r.columns[i];
        std::cout << "\n" << std::string(50, '-') << "\n";
        for (const auto& row : r.rows) {
            for (size_t i = 0; i < row.size(); i++) std::cout << (i ? " | " : "") << row[i];
            std::cout << "\n";
        }
        std::cout << "(" << r.rows.size() << " row(s))\n";
    }
    if (!r.message.empty()) std::cout << r.message << "\n";
}

// Returns false when the user asked to exit
static bool Run(Engine& engine, const std::string& input) {
    size_t start = input.find_first_not_of(" \t");
    if (start == std::string::npos) return true;
    if (input[start] == '.') {
        Print(engine.Inspect(input.substr(start)));
        return true;
    }
    for (const Statement& s : Parse(input)) {
        if (s.command == Command::EXIT) return false;
        Print(engine.Execute(s));
    }
    return true;
}

int main(int argc, char** argv) {
    std::string dir = "data", command;
    bool scripted = false, json = false;
    EngineOptions options;
    try {
        for (int i = 1; i < argc; i++) {
            std::string arg = argv[i];
            if (arg == "--data" && i + 1 < argc) {
                dir = argv[++i];
            } else if (arg == "--pool" && i + 1 < argc) {
                options.pool_pages = std::stoul(argv[++i]);
            } else if (arg == "--max-keys" && i + 1 < argc) {
                options.max_keys = std::max(3ul, std::min<unsigned long>(NODE_CAPACITY, std::stoul(argv[++i])));
            } else if (arg == "--json") {
                json = true;
            } else if (arg == "-c" && i + 1 < argc) {
                command = argv[++i];
                scripted = true;
            } else {
                std::cerr << "Usage: codeydb [--data DIR] [--pool PAGES] [--max-keys N] [--json | -c \"SQL\"]\n";
                return 2;
            }
        }

        Engine engine(dir, options);
        int status = 0;
        if (json) {
            std::string line;
            while (std::getline(std::cin, line)) std::cout << Reply(engine, line) << std::endl;
        } else if (scripted) {
            try {
                Run(engine, command);
            } catch (const DbError& e) {
                std::cerr << "Error: " << e.what() << "\n";
                status = 1;
            }
        } else {
            std::cout << "CodeyDB 2.0. Type .help for commands.\n";
            std::string line;
            while (true) {
                std::cout << (engine.InTransaction() ? "codeydb*> " : "codeydb> ") << std::flush;
                if (!std::getline(std::cin, line)) {
                    std::cout << "\n";
                    break;
                }
                try {
                    if (!Run(engine, line)) break;
                } catch (const DbError& e) {
                    std::cout << "Error: " << e.what() << "\n";
                }
            }
        }
        engine.Checkpoint();
        return status;
    } catch (const std::exception& e) {
        std::cerr << "Fatal: " << e.what() << "\n";
        return 1;
    }
}
