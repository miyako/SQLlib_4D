/*
 * Live integration tests for lib4d_sql.  They need the fixture 4D database
 * described in docs/testing.md.  The test is only registered by CMake when
 * FOURD_ENABLE_LIVE_TESTS is ON.
 */
#include "fourd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static const char *g_host = "127.0.0.1";
static unsigned int g_port = 19612;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__);        \
            failures++;                                                        \
        }                                                                      \
    } while (0)

#define REQUIRE(condition, message)                                            \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FATAL: %s (line %d)\n", message, __LINE__);       \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

static FOURD *connect_to_4d(unsigned int page_size)
{
    FOURD *cnx = fourd_init();
    FOURD_OPTIONS options;

    REQUIRE(cnx != NULL, "fourd_init");
    fourd_options_init(&options);
    options.fetch_page_size = page_size;
    {
        const char *tls = getenv("FOURD_TEST_TLS");

        if (tls != NULL && strcmp(tls, "required") == 0)
            options.tls_mode = FOURD_TLS_REQUIRED;
        else if (tls != NULL && strcmp(tls, "preferred") == 0)
            options.tls_mode = FOURD_TLS_PREFERRED;
    }
    if (fourd_connect_ex(cnx, g_host, "Designer", "", NULL, g_port,
                         &options) != FOURD_OK) {
        fprintf(stderr, "Connection failed: %s (%lld)\n", fourd_error(cnx),
                (long long)fourd_errno64(cnx));
        exit(1);
    }
    return cnx;
}

static char *field_text(FOURD_RESULT *result, unsigned int column)
{
    char *text = NULL;
    int length = 0;

    if (!fourd_field_to_utf8(result, column, &text, &length))
        return NULL;
    return text;
}

static void test_errors_and_recovery(FOURD *cnx)
{
    FOURD_RESULT *result;

    result = fourd_query(cnx, "SELECT * FROM NoSuchTable_4d_sql_test");
    CHECK(result == NULL, "missing table returns NULL");
    CHECK(fourd_errno64(cnx) > 0, "missing table sets an error code");
    CHECK(strcmp(fourd_sqlstate(cnx), "00000") != 0,
          "missing table sets SQLSTATE");

    result = fourd_query(cnx, "SELECT ID FROM Customers WHERE ID=1");
    REQUIRE(result != NULL, "connection is usable after an error");
    CHECK(fourd_next_row(result) == 1, "row after error");
    CHECK(fourd_field_long(result, 0) != NULL &&
              *fourd_field_long(result, 0) == 1,
          "ID after error");
    fourd_close_statement(result);
    fourd_free_result(result);
}

static void test_object_fields(FOURD *cnx)
{
    FOURD_RESULT *result;
    FOURD_BLOB *object;
    char *text;

    result = fourd_query(
        cnx, "SELECT extra, CAST(extra AS VARCHAR) AS extra_text "
             "FROM Customers WHERE ID=1");
    REQUIRE(result != NULL, "object query");
    REQUIRE(fourd_next_row(result) == 1, "object row");
    CHECK(fourd_get_column_type(result, 0) == VK_BLOB_OBJ,
          "4D object field has VK_BLOB_OBJ type");
    object = fourd_field_blob(result, 0);
    CHECK(object != NULL && object->length > 0, "object bytes are present");
    text = field_text(result, 1);
    CHECK(text != NULL && strstr(text, "\"rank\"") != NULL,
          "CAST(object AS VARCHAR) returns JSON");
    free(text);
    fourd_close_statement(result);
    fourd_free_result(result);
}

static void test_pagination(void)
{
    FOURD *cnx = connect_to_4d(3);
    FOURD_RESULT *result;
    int rows = 0;

    result = fourd_query(cnx, "SELECT ID FROM Customers");
    REQUIRE(result != NULL, "pagination query");
    while (fourd_next_row(result) == 1)
        rows++;
    CHECK((unsigned int)rows == (unsigned int)fourd_num_rows(result),
          "paged row count");
    CHECK(rows >= 25, "fixture has at least 25 customers");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free(cnx);
}

static void test_all_column_types(FOURD *cnx)
{
    FOURD_RESULT *result;

    result = fourd_query(cnx, "SELECT * FROM Orders WHERE ID<=2");
    REQUIRE(result != NULL, "Orders query");
    CHECK(fourd_num_columns(result) == 8, "Orders column count");
    CHECK(fourd_get_column_type(result, 2) == VK_REAL, "amount type");
    CHECK(fourd_get_column_type(result, 3) == VK_WORD, "qty type");
    CHECK(fourd_get_column_type(result, 4) == VK_LONG8, "serial type");
    CHECK(fourd_get_column_type(result, 5) == VK_DURATION, "time type");
    CHECK(fourd_get_column_type(result, 6) == VK_IMAGE, "picture type");
    CHECK(fourd_get_column_type(result, 7) == VK_BLOB, "BLOB type");
    CHECK(fourd_next_row(result) == 1, "first order");
    CHECK(fourd_field_duration(result, 5) != NULL, "time accessor");
    fourd_close_statement(result);
    fourd_free_result(result);
}

static void test_prepared_crud(FOURD *cnx)
{
    FOURD_STATEMENT *statement;
    FOURD_RESULT *result;
    FOURD_LONG id = 900001;
    FOURD_STRING name;
    FOURD_STRING email;
    FOURD_STRING notes;
    FOURD_TIMESTAMP created = {2026, 3, 15, 0};
    FOURD_BOOLEAN active = 1;
    char *text;

    static const unsigned char name16[] = {'T', 0, 'e', 0, 's', 0, 't', 0};
    static const unsigned char email16[] = {'q', 0, '@', 0, 'x', 0, 0, 0};
    static const unsigned char notes16[] = {'n', 0, 'o', 0, 't', 0, 'e', 0};

    fourd_exec(cnx, "DELETE FROM Customers WHERE ID=900001");

    name.data = (unsigned char *)name16;
    name.length = 4;
    email.data = (unsigned char *)email16;
    email.length = 3;
    notes.data = (unsigned char *)notes16;
    notes.length = 4;

    statement = fourd_prepare_statement(
        cnx, "INSERT INTO Customers (ID, name, email, created, active, notes) "
             "VALUES (?, ?, ?, ?, ?, ?)");
    REQUIRE(statement != NULL, "prepare INSERT");
    CHECK(fourd_bind_param(statement, 0, VK_LONG, &id) == FOURD_OK,
          "bind ID");
    CHECK(fourd_bind_param(statement, 1, VK_STRING, &name) == FOURD_OK,
          "bind name");
    CHECK(fourd_bind_param(statement, 2, VK_STRING, &email) == FOURD_OK,
          "bind email");
    CHECK(fourd_bind_param(statement, 3, VK_TIMESTAMP, &created) == FOURD_OK,
          "bind date");
    CHECK(fourd_bind_param(statement, 4, VK_BOOLEAN, &active) == FOURD_OK,
          "bind boolean");
    CHECK(fourd_bind_param(statement, 5, VK_STRING, &notes) == FOURD_OK,
          "bind notes");
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "execute INSERT");
    CHECK(fourd_affected_rows(cnx) == 1, "INSERT affected one row");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    result = fourd_query(cnx,
                         "SELECT name, email, active, notes FROM Customers "
                         "WHERE ID=900001");
    REQUIRE(result != NULL, "select inserted row");
    CHECK(fourd_next_row(result) == 1, "inserted row exists");
    text = field_text(result, 0);
    CHECK(text != NULL && strcmp(text, "Test") == 0, "inserted name");
    free(text);
    text = field_text(result, 1);
    CHECK(text != NULL && strcmp(text, "q@x") == 0, "inserted email");
    free(text);
    CHECK(fourd_field_boolean(result, 2) != NULL &&
              *fourd_field_boolean(result, 2) == 1,
          "inserted boolean");
    text = field_text(result, 3);
    CHECK(text != NULL && strcmp(text, "note") == 0, "inserted notes");
    free(text);
    fourd_close_statement(result);
    fourd_free_result(result);

    statement = fourd_prepare_statement(
        cnx, "UPDATE Customers SET name=?, active=? WHERE ID=?");
    name.data = (unsigned char *)name16;
    name.length = 4;
    active = 0;
    REQUIRE(statement != NULL, "prepare UPDATE");
    fourd_bind_param(statement, 0, VK_STRING, &name);
    fourd_bind_param(statement, 1, VK_BOOLEAN, &active);
    fourd_bind_param(statement, 2, VK_LONG, &id);
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "execute UPDATE");
    CHECK(fourd_affected_rows(cnx) == 1, "UPDATE affected one row");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    statement = fourd_prepare_statement(cnx, "DELETE FROM Customers WHERE ID=?");
    REQUIRE(statement != NULL, "prepare DELETE");
    fourd_bind_param(statement, 0, VK_LONG, &id);
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "execute DELETE");
    CHECK(fourd_affected_rows(cnx) == 1, "DELETE affected one row");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    result = fourd_query(cnx,
                         "SELECT ID FROM Customers WHERE ID=900001");
    REQUIRE(result != NULL, "cleanup query");
    CHECK(fourd_next_row(result) == 0, "test row was deleted");
    fourd_close_statement(result);
    fourd_free_result(result);
}

static void test_blob_update(FOURD *cnx)
{
    static unsigned char data[] = {'h', 'e', 'l', 'l', 'o', 0, 1, 2};
    FOURD_STATEMENT *statement;
    FOURD_RESULT *result;
    FOURD_BLOB blob = {8, data};
    FOURD_LONG id = 1;
    FOURD_BLOB *value;

    statement = fourd_prepare_statement(cnx,
                                        "UPDATE Orders SET doc=? WHERE ID=?");
    REQUIRE(statement != NULL, "prepare BLOB update");
    fourd_bind_param(statement, 0, VK_BLOB, &blob);
    fourd_bind_param(statement, 1, VK_LONG, &id);
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "execute BLOB update");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    result = fourd_query(cnx, "SELECT doc FROM Orders WHERE ID=1");
    REQUIRE(result != NULL, "select BLOB");
    REQUIRE(fourd_next_row(result) == 1, "BLOB row");
    value = fourd_field_blob(result, 0);
    CHECK(value != NULL && value->length == 8 &&
              memcmp(value->data, data, 8) == 0,
          "BLOB round trip");
    fourd_close_statement(result);
    fourd_free_result(result);

    REQUIRE(fourd_exec(cnx, "UPDATE Orders SET doc=NULL WHERE ID=1") == FOURD_OK,
            "clear BLOB");
}

static void test_parameter_types(FOURD *cnx)
{
    FOURD_STATEMENT *statement;
    FOURD_RESULT *result;
    FOURD_TIMESTAMP date = {2024, 1, 1, 0};
    FOURD_BOOLEAN active = 1;
    FOURD_LONG8 serial = 1000000001LL;
    FOURD_REAL amount = 1.25;
    const char *name_text = "Customer 10";
    unsigned char name16[64];
    FOURD_STRING name;
    int i;

    statement = fourd_prepare_statement(
        cnx, "SELECT COUNT(*) FROM Customers WHERE created>?");
    REQUIRE(statement != NULL, "prepare timestamp comparison");
    fourd_bind_param(statement, 0, VK_TIMESTAMP, &date);
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "timestamp parameter is accepted");
    CHECK(fourd_next_row(result) == 1, "timestamp count row");
    CHECK(fourd_field_long8(result, 0) != NULL &&
              *fourd_field_long8(result, 0) > 0,
          "timestamp comparison returns rows");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    statement = fourd_prepare_statement(
        cnx, "SELECT COUNT(*) FROM Customers WHERE active=?");
    REQUIRE(statement != NULL, "prepare boolean comparison");
    fourd_bind_param(statement, 0, VK_BOOLEAN, &active);
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "boolean parameter is accepted");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    statement = fourd_prepare_statement(
        cnx, "SELECT COUNT(*) FROM Orders WHERE serial=?");
    REQUIRE(statement != NULL, "prepare long8 comparison");
    fourd_bind_param(statement, 0, VK_LONG8, &serial);
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "long8 parameter is accepted");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    statement = fourd_prepare_statement(
        cnx, "SELECT COUNT(*) FROM Orders WHERE amount=?");
    REQUIRE(statement != NULL, "prepare real comparison");
    fourd_bind_param(statement, 0, VK_REAL, &amount);
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "real parameter is accepted");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    for (i = 0; name_text[i] != '\0'; i++) {
        name16[i * 2] = (unsigned char)name_text[i];
        name16[i * 2 + 1] = 0;
    }
    name.data = name16;
    name.length = i;
    statement = fourd_prepare_statement(
        cnx, "SELECT COUNT(*) FROM Customers WHERE name=?");
    REQUIRE(statement != NULL, "prepare string comparison");
    fourd_bind_param(statement, 0, VK_STRING, &name);
    result = fourd_exec_statement(statement);
    REQUIRE(result != NULL, "string parameter is accepted");
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);
}

static void test_unsupported_binding(FOURD *cnx)
{
    FOURD_STATEMENT *statement;
    FOURD_BLOB image = {0, NULL};

    statement = fourd_prepare_statement(
        cnx, "UPDATE Orders SET photo=? WHERE ID=1");
    REQUIRE(statement != NULL, "prepare image update");
    CHECK(fourd_bind_param(statement, 0, VK_IMAGE, &image) == FOURD_ERROR,
          "IMAGE parameters are rejected before sending");
    fourd_free_statement(statement);
    CHECK(strstr(fourd_error(cnx), "cannot bind") != NULL,
          "unsupported binding error message");
}

/* A record that was read and then rolled back while it is the first one of its
 * table: 4D counts it, but cannot send it. */
static void test_failed_record(FOURD *cnx)
{
    FOURD_RESULT *result;

    fourd_exec(cnx, "DROP TABLE IF EXISTS lib4d_sql_rows");
    REQUIRE(fourd_exec(cnx, "CREATE TABLE lib4d_sql_rows (id INT32)") ==
                FOURD_OK,
            "create table");
    fourd_exec(cnx, "START TRANSACTION");
    fourd_exec(cnx, "INSERT INTO lib4d_sql_rows (id) VALUES (1)");
    fourd_free_result(fourd_query(cnx, "SELECT * FROM lib4d_sql_rows"));
    fourd_exec(cnx, "ROLLBACK");
    result = fourd_query(cnx, "SELECT * FROM lib4d_sql_rows");
    if (result == NULL)
        CHECK(fourd_errno64(cnx) == 1220, "failed to load record");
    else
        printf("4D did not trip over the record that was rolled back\n");
    fourd_free_result(result);
    result = fourd_query(cnx, "SELECT ID FROM Customers WHERE ID=1");
    REQUIRE(result != NULL, "connection is usable after a failed record");
    CHECK(fourd_next_row(result) == 1, "row after a failed record");
    fourd_free_result(result);
}

/* Never let one of several statements fail: that crashes 4D 21.2. */
static void test_several_statements(void)
{
    FOURD *cnx = connect_to_4d(2);
    FOURD_RESULT *result;
    int i;

    fourd_exec(cnx, "DROP TABLE IF EXISTS lib4d_sql_rows");
    REQUIRE(fourd_exec(cnx, "CREATE TABLE lib4d_sql_rows (id INT32)") ==
                FOURD_OK,
            "create table");
    for (i = 1; i <= 5; i++)
        REQUIRE(fourd_exec(cnx, "INSERT INTO lib4d_sql_rows (id) VALUES (7)") ==
                    FOURD_OK,
                "insert");
    result = fourd_query(cnx, "SELECT ID FROM Customers WHERE ID=1; "
                              "SELECT id, id+1 FROM lib4d_sql_rows");
    REQUIRE(result != NULL, "two result sets");
    CHECK(fourd_num_columns(result) == 2 && fourd_num_rows(result) == 5,
          "the last statement is described");
    for (i = 0; i < 5; i++)
        CHECK(fourd_next_row(result) == 1 &&
                  fourd_field_long(result, 0) != NULL &&
                  *fourd_field_long(result, 0) == 7,
              "rows of the last statement");
    CHECK(fourd_next_row(result) == 0, "end of rows");
    fourd_free_result(result);

    result = fourd_query(cnx, "SELECT id FROM lib4d_sql_rows; "
                              "SELECT ID FROM Customers WHERE ID=1");
    REQUIRE(result != NULL, "fewer rows in the last statement");
    CHECK(fourd_next_row(result) == 1 && fourd_next_row(result) == 0, "one row");
    fourd_free_result(result);
    CHECK(fourd_exec(cnx, "SELECT id FROM lib4d_sql_rows; "
                          "UPDATE lib4d_sql_rows SET id=8") == FOURD_OK &&
              fourd_affected_rows(cnx) == 5,
          "affected rows of the last statement");
    CHECK(fourd_exec(cnx, "DROP TABLE lib4d_sql_rows") == FOURD_OK,
          "drop table");
    fourd_free(cnx);
}

int main(void)
{
    const char *value;
    FOURD *cnx;

    value = getenv("FOURD_TEST_HOST");
    if (value != NULL && value[0] != '\0')
        g_host = value;
    value = getenv("FOURD_TEST_PORT");
    if (value != NULL && value[0] != '\0')
        g_port = (unsigned int)strtoul(value, NULL, 10);

    printf("live tests against %s:%u\n", g_host, g_port);
    cnx = connect_to_4d(100);
    printf("connected, tls=%d, version=%s\n", fourd_is_tls_active(cnx),
           fourd_library_version());
    value = getenv("FOURD_TEST_TLS");
    if (value != NULL && strcmp(value, "required") == 0)
        CHECK(fourd_is_tls_active(cnx) == 1, "required TLS is active");

    test_errors_and_recovery(cnx);
    test_object_fields(cnx);
    test_pagination();
    test_all_column_types(cnx);
    test_prepared_crud(cnx);
    test_blob_update(cnx);
    test_parameter_types(cnx);
    test_unsupported_binding(cnx);
    test_failed_record(cnx);
    test_several_statements();

    fourd_free(cnx);
    if (failures != 0) {
        fprintf(stderr, "%d live test(s) failed\n", failures);
        return 1;
    }
    printf("all live tests passed\n");
    return 0;
}
