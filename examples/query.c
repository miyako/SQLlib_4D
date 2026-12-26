/*
 * Run a SQL query and print its rows.
 *
 *   fourd_example_query "SELECT ID, name FROM Customers"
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

int main(int argc, char **argv)
{
    const char *host = getenv("FOURD_HOST");
    const char *user = getenv("FOURD_USER");
    const char *password = getenv("FOURD_PASSWORD");
    unsigned int port = env_port("FOURD_PORT", FOURD_DEFAULT_PORT);
    FOURD *cnx;
    FOURD_RESULT *result;
    int row;
    int r;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <sql-query>\n", argv[0]);
        return 2;
    }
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

    result = fourd_query(cnx, argv[1]);
    if (result == NULL) {
        fprintf(stderr, "query failed [%s]: %s (%lld)\n",
                fourd_sqlstate(cnx), fourd_error(cnx),
                (long long)fourd_errno64(cnx));
        fourd_free(cnx);
        return 1;
    }

    for (r = 0; r < fourd_num_columns(result); r++) {
        if (r > 0)
            fputs(" | ", stdout);
        printf("%s:%s", fourd_get_column_name(result, r),
               stringFromType(fourd_get_column_type(result, r)));
    }
    putchar('\n');

    row = 0;
    while (fourd_next_row(result) == 1) {
        for (r = 0; r < fourd_num_columns(result); r++) {
            char *text = NULL;
            int length = 0;

            if (r > 0)
                fputs(" | ", stdout);
            if (fourd_field_is_null(result, r)) {
                fputs("NULL", stdout);
            } else if (fourd_field_to_utf8(result, r, &text, &length)) {
                printf("%s", text);
                free(text);
            } else {
                fputs("[binary]", stdout);
            }
        }
        putchar('\n');
        row++;
    }
    printf("(%d rows)\n", row);

    fourd_close_statement(result);
    fourd_free_result(result);
    fourd_free(cnx);
    return 0;
}
