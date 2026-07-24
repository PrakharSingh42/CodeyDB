#pragma once
#include <string>
#include <vector>
#include <fstream>
#include <unordered_map>
#include "parser.h"
#include "btree.h"
#include <memory>
namespace PrakharDB {

struct TableMetadata {
    std::string table_name;
    std::vector<ColumnDef> columns;
    std::string data_filename;
    std::string index_filename;
};

struct Record {
    std::vector<std::string> fields;
    bool deleted = false;
    
    std::vector<char> Serialize() const;
    static Record Deserialize(const std::vector<char>& data);
};

struct QueryResult {
    bool success = true;
    std::string error_message;
    std::vector<std::string> column_names;
    std::vector<std::vector<std::string>> rows;
    uint32_t rows_affected = 0;
};

class Engine {
public:
    Engine();
    ~Engine();
    
    QueryResult Execute(const Query& query);
    
private:
    std::unordered_map<std::string, TableMetadata> tables_;
    std::unordered_map<std::string, std::unique_ptr<BPlusTree>> indexes_;
    std::unordered_map<std::string, std::fstream> data_files_;
    
    void LoadCatalog();
    void SaveCatalog();
    void OpenTableFiles(const TableMetadata& meta);
    
    QueryResult ExecuteCreateTable(const Query& query);
    QueryResult ExecuteInsert(const Query& query);
    QueryResult ExecuteSelect(const Query& query);
    QueryResult ExecuteDelete(const Query& query);
    
    uint64_t AppendRecord(const std::string& table_name, const Record& record);
    Record ReadRecord(const std::string& table_name, uint64_t offset);
    int32_t GetPrimaryKey(const Record& record);
};

} // namespace PrakharDB