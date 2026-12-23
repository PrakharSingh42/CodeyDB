#include "parser.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include "common.h"

namespace codeydb {

namespace {

struct Token {
    std::string text;
    bool quoted = false;
};

std::vector<Token> Tokenize(const std::string& input) {
    std::vector<Token> tokens;
    const std::string punctuation = "(),;=*";
    for (size_t i = 0; i < input.size();) {
        char c = input[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            i++;
        } else if (c == '\'' || c == '"') {
            std::string value;
            for (i++;; i++) {
                if (i >= input.size()) throw DbError("Unterminated string");
                if (input[i] == c) {
                    if (i + 1 < input.size() && input[i + 1] == c) {
                        i++;  // doubled quote is a literal quote
                    } else {
                        break;
                    }
                }
                value += input[i];
            }
            i++;
            tokens.push_back({value, true});
        } else if (punctuation.find(c) != std::string::npos) {
            tokens.push_back({std::string(1, c), false});
            i++;
        } else {
            std::string word;
            while (i < input.size() && !std::isspace(static_cast<unsigned char>(input[i])) &&
                   punctuation.find(input[i]) == std::string::npos && input[i] != '\'' && input[i] != '"') {
                word += input[i++];
            }
            tokens.push_back({word, false});
        }
    }
    return tokens;
}

std::string Upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

class Reader {
public:
    explicit Reader(std::vector<Token> tokens) : tokens_(std::move(tokens)) {}

    bool Done() const { return pos_ >= tokens_.size(); }

    bool Accept(const std::string& keyword) {
        if (Done() || tokens_[pos_].quoted || Upper(tokens_[pos_].text) != keyword) return false;
        pos_++;
        return true;
    }
    void Expect(const std::string& keyword) {
        if (!Accept(keyword)) Fail("'" + keyword + "'");
    }
    // Names end up in messages and exported JSON, so restrict them
    std::string Name(const std::string& what) {
        if (Done() || tokens_[pos_].quoted || tokens_[pos_].text.empty()) Fail(what);
        for (char c : tokens_[pos_].text) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') Fail(what);
        }
        return tokens_[pos_++].text;
    }
    Literal Value() {
        if (Done()) Fail("a value");
        const Token& t = tokens_[pos_];
        if (!t.quoted && t.text.size() == 1 && std::string("(),;=*").find(t.text) != std::string::npos) {
            Fail("a value");
        }
        pos_++;
        return {t.text, t.quoted};
    }
    uint64_t Number(const std::string& what) {
        if (Done()) Fail(what);
        const std::string& s = tokens_[pos_].text;
        uint64_t n = 0;
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
        if (s.empty() || ec != std::errc() || ptr != s.data() + s.size()) Fail(what);
        pos_++;
        return n;
    }
    [[noreturn]] void Fail(const std::string& expected) const {
        std::string got = Done() ? "end of input" : "'" + tokens_[pos_].text + "'";
        throw DbError("Syntax error: expected " + expected + ", got " + got);
    }

private:
    std::vector<Token> tokens_;
    size_t pos_ = 0;
};

Condition Where(Reader& r) {
    Condition c;
    c.column = r.Name("a column name");
    r.Expect("=");
    c.value = r.Value();
    return c;
}

Statement One(Reader& r) {
    Statement s;
    s.explain = r.Accept("EXPLAIN");
    if (r.Accept("SELECT")) {
        s.command = Command::SELECT;
        r.Expect("*");
        r.Expect("FROM");
        s.table = r.Name("a table name");
        if (r.Accept("WHERE")) s.where = Where(r);
        if (r.Accept("AS")) {
            r.Expect("OF");
            s.as_of = r.Number("a commit number");
        }
        return s;
    }
    if (s.explain) r.Fail("SELECT after EXPLAIN");

    if (r.Accept("CREATE")) {
        s.command = Command::CREATE_TABLE;
        r.Expect("TABLE");
        s.table = r.Name("a table name");
        r.Expect("(");
        do {
            ColumnDef col;
            col.name = r.Name("a column name");
            col.type = Upper(r.Name("a column type"));
            if (col.type != "INT" && col.type != "TEXT") {
                throw DbError("Unknown type " + col.type + " (use INT or TEXT)");
            }
            s.columns.push_back(col);
        } while (r.Accept(","));
        r.Expect(")");
    } else if (r.Accept("INSERT")) {
        s.command = Command::INSERT;
        r.Expect("INTO");
        s.table = r.Name("a table name");
        r.Expect("VALUES");
        r.Expect("(");
        do {
            s.values.push_back(r.Value());
        } while (r.Accept(","));
        r.Expect(")");
    } else if (r.Accept("UPDATE")) {
        s.command = Command::UPDATE;
        s.table = r.Name("a table name");
        r.Expect("SET");
        do {
            std::string column = r.Name("a column name");
            r.Expect("=");
            s.assignments.push_back({column, r.Value()});
        } while (r.Accept(","));
        r.Expect("WHERE");
        s.where = Where(r);
    } else if (r.Accept("DELETE")) {
        s.command = Command::DELETE;
        r.Expect("FROM");
        s.table = r.Name("a table name");
        r.Expect("WHERE");
        s.where = Where(r);
    } else if (r.Accept("HISTORY")) {
        s.command = Command::HISTORY;
        s.table = r.Name("a table name");
        r.Expect("WHERE");
        s.where = Where(r);
    } else if (r.Accept("TAIL")) {
        s.command = Command::TAIL;
        s.table = r.Name("a table name");
        if (r.Accept("FROM")) s.from = r.Number("a commit number");
    } else if (r.Accept("BEGIN")) {
        s.command = Command::BEGIN;
    } else if (r.Accept("COMMIT")) {
        s.command = Command::COMMIT;
    } else if (r.Accept("ROLLBACK")) {
        s.command = Command::ROLLBACK;
    } else if (r.Accept("EXIT") || r.Accept("QUIT")) {
        s.command = Command::EXIT;
    } else {
        r.Fail("a statement");
    }
    return s;
}

} // namespace

std::vector<Statement> Parse(const std::string& sql) {
    Reader r(Tokenize(sql));
    std::vector<Statement> statements;
    while (!r.Done()) {
        if (r.Accept(";")) continue;
        statements.push_back(One(r));
        if (!r.Done()) r.Expect(";");
    }
    return statements;
}

} // namespace codeydb
