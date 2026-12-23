#pragma once
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace codeydb {

enum class Command {
    CREATE_TABLE, INSERT, SELECT, UPDATE, DELETE, BEGIN, COMMIT, ROLLBACK,
    HISTORY, TAIL, EXIT
};

struct Literal {
    std::string text;
    bool quoted = false;
};

struct ColumnDef {
    std::string name;
    std::string type;  // "INT" or "TEXT"
};

struct Condition {
    std::string column;
    Literal value;
};

struct Statement {
    Command command = Command::EXIT;
    std::string table;
    std::vector<ColumnDef> columns;                       // CREATE TABLE
    std::vector<Literal> values;                          // INSERT
    std::vector<std::pair<std::string, Literal>> assignments;  // UPDATE
    std::optional<Condition> where;
    std::optional<uint64_t> as_of;                        // SELECT
    uint64_t from = 0;                                    // TAIL
    bool explain = false;
};

// Parses any number of ';' separated statements. Throws DbError with a message
// saying what was expected.
std::vector<Statement> Parse(const std::string& sql);

} // namespace codeydb
