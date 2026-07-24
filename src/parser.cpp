#include "parser.h"
#include <sstream>
#include <algorithm>
#include <cctype>

namespace PrakharDB {

std::vector<std::string> Parser::Tokenize(const std::string& input) {
    std::vector<std::string> tokens;
    std::string current;
    bool in_quotes = false;
    
    for (char c : input) {
        if (c == '\'' || c == '"') {
            in_quotes = !in_quotes;
            continue;
        }
        
        if (in_quotes) {
            current += c;
        } else if (c == ' ' || c == ',' || c == '(' || c == ')' || c == ';') {
            if (!current.empty()) {
                tokens.push_back(current);
                current.clear();
            }
            if (c == '(' || c == ')' || c == ',') {
                tokens.push_back(std::string(1, c));
            }
        } else {
            current += c;
        }
    }
    
    if (!current.empty()) {
        tokens.push_back(current);
    }
    
    return tokens;
}

Query Parser::Parse(const std::string& input) {
    auto tokens = Tokenize(input);
    
    if (tokens.empty()) {
        Query q;
        q.type = QueryType::UNKNOWN;
        return q;
    }
    
    // Convert first token to uppercase for comparison
    std::string command = tokens[0];
    std::transform(command.begin(), command.end(), command.begin(), ::toupper);
    
    if (command == "CREATE") {
        return ParseCreate(tokens);
    } else if (command == "INSERT") {
        return ParseInsert(tokens);
    } else if (command == "SELECT") {
        return ParseSelect(tokens);
    } else if (command == "DELETE") {
        return ParseDelete(tokens);
    } else if (command == "EXIT" || command == "QUIT") {
        Query q;
        q.type = QueryType::EXIT;
        return q;
    }
    
    Query q;
    q.type = QueryType::UNKNOWN;
    return q;
}

Query Parser::ParseCreate(const std::vector<std::string>& tokens) {
    Query q;
    q.type = QueryType::CREATE_TABLE;
    
    // CREATE TABLE tablename (col1 TYPE, col2 TYPE, ...)
    if (tokens.size() < 5 || tokens[1] != "TABLE") {
        return q;
    }
    
    q.table_name = tokens[2];
    
    // Parse columns
    size_t i = 4;  // Skip past '('
    while (i < tokens.size() && tokens[i] != ")") {
        ColumnDef col;
        col.name = tokens[i];
        col.type = tokens[i + 1];
        q.columns.push_back(col);
        i += 2;
        if (i < tokens.size() && tokens[i] == ",") {
            i++;
        }
    }
    
    return q;
}

Query Parser::ParseInsert(const std::vector<std::string>& tokens) {
    Query q;
    q.type = QueryType::INSERT;
    
    // INSERT INTO tablename VALUES (val1, val2, ...)
    if (tokens.size() < 6 || tokens[1] != "INTO") {
        return q;
    }
    
    q.table_name = tokens[2];
    
    // Parse values
    size_t i = 5;  // Skip past '(' after VALUES
    while (i < tokens.size() && tokens[i] != ")") {
        q.values.push_back(tokens[i]);
        i++;
        if (i < tokens.size() && tokens[i] == ",") {
            i++;
        }
    }
    
    return q;
}

Query Parser::ParseSelect(const std::vector<std::string>& tokens) {
    Query q;
    q.type = QueryType::SELECT;
    
    // SELECT * FROM tablename [WHERE col = value]
    if (tokens.size() < 4 || tokens[1] != "*" || tokens[2] != "FROM") {
        return q;
    }
    
    q.table_name = tokens[3];
    
    // Check for WHERE clause
    if (tokens.size() > 4 && tokens[4] == "WHERE") {
        q.has_where = true;
        q.where_column = tokens[5];
        // tokens[6] should be '='
        q.where_value = tokens[7];
    }
    
    return q;
}

Query Parser::ParseDelete(const std::vector<std::string>& tokens) {
    Query q;
    q.type = QueryType::DELETE;
    
    // DELETE FROM tablename WHERE col = value
    if (tokens.size() < 6 || tokens[1] != "FROM") {
        return q;
    }
    
    q.table_name = tokens[2];
    
    if (tokens.size() > 3 && tokens[3] == "WHERE") {
        q.has_where = true;
        q.where_column = tokens[4];
        // tokens[5] should be '='
        q.where_value = tokens[6];
    }
    
    return q;
}

} // namespace PrakharDB