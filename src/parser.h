#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace PrakharDB {

enum class QueryType {
    CREATE_TABLE,
    INSERT,
    SELECT,
    DELETE,
    EXIT,
    UNKNOWN
};

struct ColumnDef {
    std::string name;
    std::string type;
};

struct Query {
    QueryType type = QueryType::UNKNOWN;
    std::string table_name;
    std::vector<ColumnDef> columns;     // For CREATE TABLE
    std::vector<std::string> values;    // For INSERT
    std::string where_column;           // For SELECT/DELETE WHERE
    std::string where_value;            // For SELECT/DELETE WHERE
    bool has_where = false;
};

class Parser {
public:
    static Query Parse(const std::string& input);
    
private:
    static std::vector<std::string> Tokenize(const std::string& input);
    static Query ParseCreate(const std::vector<std::string>& tokens);
    static Query ParseInsert(const std::vector<std::string>& tokens);
    static Query ParseSelect(const std::vector<std::string>& tokens);
    static Query ParseDelete(const std::vector<std::string>& tokens);
};

} // namespace PrakharDB