#include "engine.h"
#include <iostream>
#include <sstream>
#include <filesystem>
#include <algorithm>
#include <cstring>

namespace PrakharDB {

// Record serialization
std::vector<char> Record::Serialize() const {
    std::vector<char> data;
    
    // Calculate total size
    uint32_t total_size = 0;
    for (const auto& field : fields) {
        total_size += sizeof(uint32_t) + field.size();  // length prefix + data
    }
    
    data.resize(sizeof(uint32_t) + total_size + sizeof(bool));
    
    // Write total size
    char* ptr = data.data();
    memcpy(ptr, &total_size, sizeof(uint32_t));
    ptr += sizeof(uint32_t);
    
    // Write each field
    for (const auto& field : fields) {
        uint32_t field_len = field.size();
        memcpy(ptr, &field_len, sizeof(uint32_t));
        ptr += sizeof(uint32_t);
        memcpy(ptr, field.data(), field_len);
        ptr += field_len;
    }
    
    // Write deleted flag
    memcpy(ptr, &deleted, sizeof(bool));
    
    return data;
}

Record Record::Deserialize(const std::vector<char>& data) {
    Record record;
    
    if (data.size() < sizeof(uint32_t) + sizeof(bool)) {
        return record;
    }
    
    const char* ptr = data.data();
    uint32_t total_size;
    memcpy(&total_size, ptr, sizeof(uint32_t));
    ptr += sizeof(uint32_t);
    
    // Read fields until we've read total_size bytes
    uint32_t bytes_read = 0;
    while (bytes_read < total_size) {
        uint32_t field_len;
        memcpy(&field_len, ptr, sizeof(uint32_t));
        ptr += sizeof(uint32_t);
        
        std::string field(ptr, field_len);
        record.fields.push_back(field);
        
        ptr += field_len;
        bytes_read += sizeof(uint32_t) + field_len;
    }
    
    // Read deleted flag
    memcpy(&record.deleted, ptr, sizeof(bool));
    
    return record;
}

Engine::Engine() {
    // Create data directory if it doesn't exist
    std::filesystem::create_directories("data");
    
    LoadCatalog();
}

Engine::~Engine() {
    // Close all data files
    for (auto& [name, file] : data_files_) {
        if (file.is_open()) {
            file.close();
        }
    }
}

void Engine::LoadCatalog() {
    std::ifstream catalog("data/catalog.meta");
    if (!catalog.is_open()) {
        return;  // No catalog yet
    }
    
    std::string line;
    while (std::getline(catalog, line)) {
        if (line.empty()) continue;
        
        std::stringstream ss(line);
        std::string table_name, pk_column, columns_str;
        
        std::getline(ss, table_name, '|');
        std::getline(ss, pk_column, '|');
        std::getline(ss, columns_str, '|');
        
        TableMetadata meta;
        meta.table_name = table_name;
        meta.data_filename = "data/" + table_name + ".dat";
        meta.index_filename = "data/" + table_name + ".idx";
        
        // Parse columns
        std::stringstream col_ss(columns_str);
        std::string col_def;
        while (std::getline(col_ss, col_def, ',')) {
            std::stringstream def_ss(col_def);
            std::string col_name, col_type;
            std::getline(def_ss, col_name, ':');
            std::getline(def_ss, col_type, ':');
            
            ColumnDef col;
            col.name = col_name;
            col.type = col_type;
            meta.columns.push_back(col);
        }
        
        tables_[table_name] = meta;
        OpenTableFiles(meta);
        
        // Open index
        indexes_[table_name] = std::make_unique<BPlusTree>(meta.index_filename);
    }
    
    catalog.close();
}

void Engine::SaveCatalog() {
    std::ofstream catalog("data/catalog.meta");
    
    for (const auto& [name, meta] : tables_) {
        catalog << meta.table_name << "|";
        catalog << meta.columns[0].name << "|";  // Primary key is first column
        
        for (size_t i = 0; i < meta.columns.size(); i++) {
            catalog << meta.columns[i].name << ":" << meta.columns[i].type;
            if (i < meta.columns.size() - 1) {
                catalog << ",";
            }
        }
        catalog << "\n";
    }
    
    catalog.close();
}

void Engine::OpenTableFiles(const TableMetadata& meta) {
    // Open data file
    std::fstream data_file(meta.data_filename, 
                          std::ios::in | std::ios::out | std::ios::binary | std::ios::app);
    if (!data_file.is_open()) {
        data_file.open(meta.data_filename, 
                      std::ios::out | std::ios::binary);
        data_file.close();
        data_file.open(meta.data_filename, 
                      std::ios::in | std::ios::out | std::ios::binary);
    }
    data_files_[meta.table_name] = std::move(data_file);
}

QueryResult Engine::Execute(const Query& query) {
    switch (query.type) {
        case QueryType::CREATE_TABLE:
            return ExecuteCreateTable(query);
        case QueryType::INSERT:
            return ExecuteInsert(query);
        case QueryType::SELECT:
            return ExecuteSelect(query);
        case QueryType::DELETE:
            return ExecuteDelete(query);
        default:
            QueryResult result;
            result.success = false;
            result.error_message = "Unknown query type";
            return result;
    }
}

QueryResult Engine::ExecuteCreateTable(const Query& query) {
    QueryResult result;
    
    // Check if table already exists
    if (tables_.find(query.table_name) != tables_.end()) {
        result.success = false;
        result.error_message = "Table already exists: " + query.table_name;
        return result;
    }
    
    // Create metadata
    TableMetadata meta;
    meta.table_name = query.table_name;
    meta.columns = query.columns;
    meta.data_filename = "data/" + query.table_name + ".dat";
    meta.index_filename = "data/" + query.table_name + ".idx";
    
    // Create files
    OpenTableFiles(meta);
    
    // Create index
    indexes_[query.table_name] = std::make_unique<BPlusTree>(meta.index_filename);
    
    // Save metadata
    tables_[query.table_name] = meta;
    SaveCatalog();
    
    result.success = true;
    result.rows_affected = 0;
    
    return result;
}

QueryResult Engine::ExecuteInsert(const Query& query) {
    QueryResult result;
    
    // Check if table exists
    auto it = tables_.find(query.table_name);
    if (it == tables_.end()) {
        result.success = false;
        result.error_message = "Table not found: " + query.table_name;
        return result;
    }
    
    // Create record
    Record record;
    record.fields = query.values;
    record.deleted = false;
    
    // Append to data file
    uint64_t offset = AppendRecord(query.table_name, record);
    
    // Get primary key (first field) and insert into index
    if (!record.fields.empty()) {
        int32_t key = std::stoi(record.fields[0]);
        indexes_[query.table_name]->Insert(key, offset);
    }
    
    result.success = true;
    result.rows_affected = 1;
    
    return result;
}

QueryResult Engine::ExecuteSelect(const Query& query) {
    QueryResult result;
    
    // Check if table exists
    auto it = tables_.find(query.table_name);
    if (it == tables_.end()) {
        result.success = false;
        result.error_message = "Table not found: " + query.table_name;
        return result;
    }
    
    // Set column names
    for (const auto& col : it->second.columns) {
        result.column_names.push_back(col.name);
    }
    
    if (query.has_where && query.where_column == it->second.columns[0].name) {
        // Use index for primary key lookup
        int32_t key = std::stoi(query.where_value);
        uint64_t offset;
        
        if (indexes_[query.table_name]->Search(key, offset)) {
            Record record = ReadRecord(query.table_name, offset);
            if (!record.deleted) {
                result.rows.push_back(record.fields);
            }
        }
    } else {
        // Full table scan
        auto& data_file = data_files_[query.table_name];
        data_file.seekg(0);
        
        while (data_file.peek() != EOF) {
            // Read record size
            uint32_t total_size;
            data_file.read(reinterpret_cast<char*>(&total_size), sizeof(uint32_t));
            
            if (data_file.eof()) break;
            
            // Read record data
            std::vector<char> buffer(sizeof(uint32_t) + total_size + sizeof(bool));
            memcpy(buffer.data(), &total_size, sizeof(uint32_t));
            data_file.read(buffer.data() + sizeof(uint32_t), total_size + sizeof(bool));
            
            Record record = Record::Deserialize(buffer);
            
            if (!record.deleted) {
                if (query.has_where) {
                    // Simple WHERE filter (non-indexed column)
                    bool match = false;
                    for (size_t i = 0; i < it->second.columns.size(); i++) {
                        if (it->second.columns[i].name == query.where_column) {
                            if (i < record.fields.size() && 
                                record.fields[i] == query.where_value) {
                                match = true;
                            }
                            break;
                        }
                    }
                    if (match) {
                        result.rows.push_back(record.fields);
                    }
                } else {
                    result.rows.push_back(record.fields);
                }
            }
        }
    }
    
    result.success = true;
    return result;
}

QueryResult Engine::ExecuteDelete(const Query& query) {
    QueryResult result;
    
    // Check if table exists
    auto it = tables_.find(query.table_name);
    if (it == tables_.end()) {
        result.success = false;
        result.error_message = "Table not found: " + query.table_name;
        return result;
    }
    
    if (!query.has_where) {
        result.success = false;
        result.error_message = "DELETE requires WHERE clause";
        return result;
    }
    
    // Only support delete by primary key
    if (query.where_column != it->second.columns[0].name) {
        result.success = false;
        result.error_message = "DELETE only supported by primary key";
        return result;
    }
    
    int32_t key = std::stoi(query.where_value);
    uint64_t offset;
    
    if (indexes_[query.table_name]->Search(key, offset)) {
        Record record = ReadRecord(query.table_name, offset);
        if (!record.deleted) {
            // Mark as deleted
            record.deleted = true;
            
            // Write back
            auto& data_file = data_files_[query.table_name];
            auto serialized = record.Serialize();
            data_file.seekp(offset);
            data_file.write(serialized.data(), serialized.size());
            data_file.flush();
            
            // Remove from index
            indexes_[query.table_name]->Remove(key);
            
            result.rows_affected = 1;
        }
    }
    
    result.success = true;
    return result;
}

uint64_t Engine::AppendRecord(const std::string& table_name, const Record& record) {
    auto& data_file = data_files_[table_name];
    
    // Seek to end
    data_file.seekp(0, std::ios::end);
    uint64_t offset = data_file.tellp();
    
    // Write record
    auto serialized = record.Serialize();
    data_file.write(serialized.data(), serialized.size());
    data_file.flush();
    
    return offset;
}

Record Engine::ReadRecord(const std::string& table_name, uint64_t offset) {
    auto& data_file = data_files_[table_name];
    
    // Seek to offset
    data_file.seekg(offset);
    
    // Read total size
    uint32_t total_size;
    data_file.read(reinterpret_cast<char*>(&total_size), sizeof(uint32_t));
    
    // Read rest of record
    std::vector<char> buffer(sizeof(uint32_t) + total_size + sizeof(bool));
    memcpy(buffer.data(), &total_size, sizeof(uint32_t));
    data_file.read(buffer.data() + sizeof(uint32_t), total_size + sizeof(bool));
    
    return Record::Deserialize(buffer);
}

int32_t Engine::GetPrimaryKey(const Record& record) {
    if (record.fields.empty()) return 0;
    return std::stoi(record.fields[0]);
}

} // namespace PrakharDB