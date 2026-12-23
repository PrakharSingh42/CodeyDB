#include "test.h"

using namespace codeydb;

TEST(LowercaseKeywordsAndQuoting) {
    TempDir dir;
    Engine db(dir.path, TestOptions());
    db.Execute("create table u (id int, name text)");
    db.Execute("insert into u values (1, ''); insert into u values (2, ',')");
    db.Execute("insert into u values (3, ')'); insert into u values (4, 'it''s; here')");
    CHECK((db.Execute("select * from u").rows ==
           Rows{{"1", ""}, {"2", ","}, {"3", ")"}, {"4", "it's; here"}}));
}

TEST(SyntaxErrors) {
    for (const char* sql : {"CREATE TABLE u", "CREATE TABLE u (id)", "CREATE TABLE u (id INT,)",
                            "CREATE TABLE ../u (id INT)", "CREATE TABLE u (id BLOB)",
                            "INSERT INTO u VALUES ()", "INSERT INTO u VALUES (1,", "INSERT INTO u VALUES (1 2)",
                            "SELECT * FROM u WHERE", "SELECT * FROM u AS OF x", "UPDATE u SET a = 1",
                            "DELETE FROM u", "DROP TABLE u", "SELECT * FROM u SELECT * FROM u",
                            "INSERT INTO u VALUES ('open)", "EXPLAIN DELETE FROM u WHERE id = 1"}) {
        CHECK_ERROR(Parse(sql));
    }
}

TEST(CrudAndValidation) {
    TempDir dir;
    Engine db(dir.path, TestOptions());
    db.Execute("CREATE TABLE u (id INT, name TEXT, age INT)");
    db.Execute("INSERT INTO u VALUES (1, 'a', 30)");
    db.Execute("INSERT INTO u VALUES (-5, 'b', 40)");

    CHECK_ERROR(db.Execute("INSERT INTO u VALUES (1, 'dup', 1)"));
    CHECK_ERROR(db.Execute("INSERT INTO u VALUES ('x', 'b', 1)"));
    CHECK_ERROR(db.Execute("INSERT INTO u VALUES (2, 'b', 'old')"));
    CHECK_ERROR(db.Execute("INSERT INTO u VALUES (2)"));
    CHECK_ERROR(db.Execute("UPDATE u SET id = 9 WHERE id = 1"));
    CHECK_ERROR(db.Execute("UPDATE u SET nope = 9 WHERE id = 1"));
    CHECK_ERROR(db.Execute("DELETE FROM u WHERE name = 'a'"));
    CHECK_ERROR(db.Execute("SELECT * FROM missing"));
    CHECK_ERROR(db.Execute("CREATE TABLE u (id INT)"));
    CHECK_ERROR(db.Execute("CREATE TABLE t (name TEXT)"));
    CHECK_ERROR(db.Execute("INSERT INTO u VALUES (3, '" + std::string(5000, 'x') + "', 1)"));

    CHECK(db.Execute("UPDATE u SET name = 'z', age = 31 WHERE id = 1").rows_affected == 1);
    CHECK(db.Execute("UPDATE u SET age = 1 WHERE id = 99").rows_affected == 0);
    CHECK((db.Execute("SELECT * FROM u").rows == Rows{{"-5", "b", "40"}, {"1", "z", "31"}}));
    CHECK((db.Execute("SELECT * FROM u WHERE age = 31").rows == Rows{{"1", "z", "31"}}));
    CHECK(db.Execute("DELETE FROM u WHERE id = 1").rows_affected == 1);
    CHECK(db.Execute("DELETE FROM u WHERE id = 1").rows_affected == 0);
    CHECK(db.Execute("SELECT * FROM u").rows.size() == 1);
    db.Execute("INSERT INTO u VALUES (1, 'again', 2)");
    CHECK(db.Execute("SELECT * FROM u").rows.size() == 2);
}
