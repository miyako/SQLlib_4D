/*
 * Prepared statement and 4D object-field example.
 *
 *   fourd_example_params
 *
 * Connection defaults can be overridden with FOURD_HOST, FOURD_PORT,
 * FOURD_USER and FOURD_PASSWORD.
 */
#include "fourd.h"

#include <stdio.h>
#include <stdlib.h>

static unsigned int env_port(const char *name, unsigned int fallback)
{
    const char *value = getenv(name);

    if (value == NULL || value[0] == '\0')
        return fallback;
    return (unsigned int)strtoul(value, NULL, 10);
}

int main(void)
{
    const char *host = getenv("FOURD_HOST");
    const char *user = getenv("FOURD_USER");
    const char *password = getenv("FOURD_PASSWORD");
    unsigned int port = env_port("FOURD_PORT", FOURD_DEFAULT_PORT);
    FOURD *cnx;
    FOURD_STATEMENT *statement;
    FOURD_RESULT *result;
    FOURD_LONG id = 1;

    if (host == NULL || host[0] == '\0')
        host = "127.0.0.1";
    if (user == NULL || user[0] == '\0')
        user = "Designer";
    if (password == NULL)
        password = "";

    cnx = fourd_init();
    if (cnx == NULL) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    if (fourd_connect(cnx, host, user, password, NULL, port) != FOURD_OK) {
        fprintf(stderr, "connect failed: %s (%lld)\n", fourd_error(cnx),
                (long long)fourd_errno64(cnx));
        fourd_free(cnx);
        return 1;
    }

    statement = fourd_prepare_statement(
        cnx, "SELECT ID, name FROM Customers WHERE ID=?");
    if (statement == NULL) {
        fprintf(stderr, "prepare failed: %s\n", fourd_error(cnx));
        fourd_free(cnx);
        return 1;
    }
    fourd_bind_param(statement, 0, VK_LONG, &id);

    result = fourd_exec_statement(statement);
    if (result == NULL) {
        fprintf(stderr, "execute failed: %s\n", fourd_error(cnx));
        fourd_free_statement(statement);
        fourd_free(cnx);
        return 1;
    }
    if (fourd_next_row(result) == 1) {
        char *name = NULL;
        int length = 0;

        fourd_field_to_utf8(result, 1, &name, &length);
        printf("customer %d: %s\n", (int)*fourd_field_long(result, 0),
               name != NULL ? name : "(null)");
        free(name);
    }
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free_statement(statement);

    result = fourd_query(
        cnx, "SELECT CAST(extra AS VARCHAR) AS extra FROM Customers WHERE ID=1");
    if (result == NULL) {
        fprintf(stderr, "object query failed: %s\n", fourd_error(cnx));
        fourd_free(cnx);
        return 1;
    }
    if (fourd_next_row(result) == 1) {
        char *text = NULL;
        int length = 0;

        if (fourd_field_to_utf8(result, 0, &text, &length))
            printf("object field as JSON: %s\n", text != NULL ? text : "(null)");
        free(text);
    }
    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free(cnx);
    return 0;
}
