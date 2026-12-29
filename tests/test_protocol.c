/*
 * Runs the client against a small scripted server, so no 4D is needed.  The
 * replies to queries are what 4D 21.2 sends, shortened where possible.
 */
#include "fourd_int.h"

#include <time.h>

#if defined(_WIN32)
#  include <process.h>
#  include <windows.h>
typedef HANDLE THREAD;
#else
#  include <fcntl.h>
#  include <pthread.h>
#  include <sys/resource.h>
#  include <sys/select.h>
typedef pthread_t THREAD;
#endif

#ifdef FOURD_WITH_TLS
#  include <openssl/err.h>
#  include <openssl/pem.h>
#  include <openssl/rsa.h>
#  include <openssl/ssl.h>
#  include <openssl/x509v3.h>
#endif

static int failures = 0;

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

/* ------------------------------------------------------------------ */
/* Scripted server                                                    */
/* ------------------------------------------------------------------ */
typedef struct {
    const char *data; /* NULL ends the script */
    size_t size;
    unsigned int delay_ms;
} REPLY;

#define REPLY_OF(text) {text, sizeof(text) - 1, 0}
#define LATE_REPLY_OF(text, delay) {text, sizeof(text) - 1, delay}

typedef struct {
    SOCKET listener;
    unsigned int port;
    const REPLY *replies; /* for EXECUTE-STATEMENT and FETCH-RESULT */
    int silent; /* accept, and never say a word */
    int hang_up; /* close the connection after the last reply */
    void *tls_ctx;
    int peer_sent_certificate;
    char log[32768]; /* everything the client sent */
    size_t log_size;
    THREAD thread;
} SERVER;

static int server_read(SOCKET fd, void *tls, char *data, int size)
{
#ifdef FOURD_WITH_TLS
    if (tls != NULL)
        return SSL_read((SSL *)tls, data, size);
#endif
    (void)tls;
    return (int)recv(fd, data, size, 0);
}

static void server_write(SOCKET fd, void *tls, const char *data, size_t size)
{
#ifdef FOURD_WITH_TLS
    if (tls != NULL) {
        SSL_write((SSL *)tls, data, (int)size);
        return;
    }
#endif
    (void)tls;
    send(fd, data, (int)size, 0);
}

static void server_talk(SERVER *server, SOCKET fd, void *tls)
{
    const REPLY *reply = server->replies;
    int closed[16];
    int nb_closed = 0;
    size_t start = 0;

    for (;;) {
        const char *request;
        int n;

        /* One request at a time: none of these tests sends parameters. */
        while (strstr(server->log + start, "\r\n\r\n") == NULL) {
            n = server_read(fd, tls, server->log + server->log_size,
                            (int)(sizeof(server->log) - server->log_size - 1));
            if (n <= 0)
                return;
            server->log_size += (size_t)n;
            server->log[server->log_size] = '\0';
        }
        request = server->log + start;
        start = server->log_size;
        if (server->silent)
            continue;

        if (strstr(request, "EXECUTE-STATEMENT") != NULL ||
            strstr(request, "FETCH-RESULT") != NULL) {
            if (reply == NULL || reply->data == NULL)
                return;
            fourd_sleep_ms(reply->delay_ms);
            server_write(fd, tls, reply->data, reply->size);
            reply++;
            if (server->hang_up && reply->data == NULL)
                return;
        } else if (strstr(request, "CLOSE-STATEMENT") != NULL) {
            int id = atoi(strstr(request, "STATEMENT-ID:") + 13);
            int i;

            for (i = 0; i < nb_closed && closed[i] != id; i++)
                ;
            if (i < nb_closed) {
                static const char unknown[] =
                    "001 ERROR\r\nError-Code:3005\r\n"
                    "Error-Description:Invalid statement ID.\r\n\r\n";

                server_write(fd, tls, unknown, sizeof(unknown) - 1);
            } else {
                if (nb_closed < 16)
                    closed[nb_closed++] = id;
                server_write(fd, tls, "001 OK\r\n\r\n", 10);
            }
        } else {
            server_write(fd, tls, "001 OK\r\n\r\n", 10);
        }
    }
}

#if defined(_WIN32)
static unsigned __stdcall server_main(void *argument)
#else
static void *server_main(void *argument)
#endif
{
    SERVER *server = (SERVER *)argument;
    SOCKET fd = accept(server->listener, NULL, NULL);
    void *tls = NULL;
    int ok = fd != INVALID_SOCKET;

#ifdef FOURD_WITH_TLS
    if (ok && server->tls_ctx != NULL) {
        tls = SSL_new((SSL_CTX *)server->tls_ctx);
        SSL_set_fd((SSL *)tls, (int)fd);
        ok = SSL_accept((SSL *)tls) == 1;
        if (ok) {
            X509 *peer = SSL_get1_peer_certificate((SSL *)tls);

            server->peer_sent_certificate = peer != NULL;
            X509_free(peer);
        }
    }
#endif
    if (ok)
        server_talk(server, fd, tls);
#ifdef FOURD_WITH_TLS
    SSL_free((SSL *)tls);
    ERR_clear_error();
#endif
    if (fd != INVALID_SOCKET)
        closesocket(fd);
    return 0;
}

/* Listens on a free port of 127.0.0.1 or, if it exists, ::1. */
static int server_start(SERVER *server, const REPLY *replies, int ipv6)
{
    struct sockaddr_storage address;
    socklen_t size;

    server->replies = replies;
    server->log_size = 0;
    server->log[0] = '\0';
    memset(&address, 0, sizeof(address));
    if (ipv6) {
        struct sockaddr_in6 *in6 = (struct sockaddr_in6 *)&address;

        in6->sin6_family = AF_INET6;
        in6->sin6_addr = in6addr_loopback;
        size = sizeof(*in6);
    } else {
        struct sockaddr_in *in = (struct sockaddr_in *)&address;

        in->sin_family = AF_INET;
        in->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        size = sizeof(*in);
    }
    server->listener = socket(address.ss_family, SOCK_STREAM, 0);
    if (server->listener == INVALID_SOCKET)
        return 1;
    if (bind(server->listener, (struct sockaddr *)&address, size) != 0 ||
        listen(server->listener, 1) != 0 ||
        getsockname(server->listener, (struct sockaddr *)&address, &size) !=
            0) {
        closesocket(server->listener);
        return 1;
    }
    server->port = ntohs(ipv6 ? ((struct sockaddr_in6 *)&address)->sin6_port
                              : ((struct sockaddr_in *)&address)->sin_port);
#if defined(_WIN32)
    server->thread =
        (HANDLE)_beginthreadex(NULL, 0, server_main, server, 0, NULL);
    REQUIRE(server->thread != 0, "server thread");
#else
    REQUIRE(pthread_create(&server->thread, NULL, server_main, server) == 0,
            "server thread");
#endif
    return 0;
}

/* Waits for the client to be done, after which the log can be read. */
static void server_stop(SERVER *server)
{
#if defined(_WIN32)
    WaitForSingleObject(server->thread, INFINITE);
    CloseHandle(server->thread);
#else
    pthread_join(server->thread, NULL);
#endif
    closesocket(server->listener);
}

static int requests(const SERVER *server, const char *text)
{
    const char *p = server->log;
    int count = 0;

    while ((p = strstr(p, text)) != NULL) {
        count++;
        p += strlen(text);
    }
    return count;
}

static FOURD *open_plain(SERVER *server, const REPLY *replies,
                         unsigned int page_size)
{
    FOURD *cnx = fourd_init();
    FOURD_OPTIONS options;

    REQUIRE(cnx != NULL, "fourd_init");
    REQUIRE(server_start(server, replies, 0) == 0, "listen");
    fourd_options_init(&options);
    options.fetch_page_size = page_size;
    REQUIRE(fourd_connect_ex(cnx, "127.0.0.1", "Designer", "", NULL,
                             server->port, &options) == FOURD_OK,
            "connect to the test server");
    return cnx;
}

static FOURD_LONG long_at(FOURD_RESULT *result, unsigned int column)
{
    FOURD_LONG *value = fourd_field_long(result, column);

    return value != NULL ? *value : -99;
}

/* ------------------------------------------------------------------ */
/* Replies                                                            */
/* ------------------------------------------------------------------ */
#define HEAD(id, type, count, sent, types, updateable)                         \
    "002 OK\r\nStatement-ID:" id "\r\nCommand-Count:1\r\nResult-Type:" type    \
    " \r\nColumn-Count:1 \r\nRow-Count:" count " \r\nColumn-Types:" types      \
    " \r\nColumn-Aliases-Base64:W0lEXSA=\r\nColumn-Updateability:" updateable  \
    "\r\nRow-Count-Sent:" sent "\r\n\r\n"

#define ROW(record, id) "1" record "\0\0\0" "1" id "\0\0\0"
#define LOAD_FAILED "\xff\xc4\x04\0\0" /* 1220 */
#define NO_MORE_ROWS "\xff\xe9\x03\0\0" /* 1001 */

#define ONE_ROW(id) HEAD(id, "Result-Set", "1", "1", "VK_LONG", " Y") ROW("\0", "\7")
#define UPDATED(id, n) HEAD(id, "Update-Count", "1", "1", "VK_LONG8", "") n "\0\0\0\0\0\0\0"

/* ------------------------------------------------------------------ */
/* Tests                                                              */
/* ------------------------------------------------------------------ */
static void test_image_types(void)
{
    static SERVER server;
    FOURD *cnx = open_plain(&server, NULL, 100);

    fourd_free(cnx);
    server_stop(&server);
    CHECK(requests(&server, "\r\nPREFERRED-IMAGE-TYPES:\r\n") == 1,
          "pictures are asked for in the format they are stored in");
}

static void test_failed_row(void)
{
    static const REPLY replies[] = {
        REPLY_OF(HEAD("9", "Result-Set", "3", "3", "VK_LONG", " Y") LOAD_FAILED),
        REPLY_OF(ONE_ROW("10")),
        /* without a record number, the marker is in place of the first cell */
        REPLY_OF(HEAD("11", "Result-Set", "3", "3", "VK_LONG", " N")
                 "1\1\0\0\0" LOAD_FAILED),
        REPLY_OF(ONE_ROW("12")),
        /* two pages, the second one fails and then works */
        REPLY_OF(HEAD("13", "Result-Set", "3", "1", "VK_LONG", " Y")
                 ROW("\0", "\1")),
        REPLY_OF("003 OK\r\n\r\n" ROW("\1", "\2") LOAD_FAILED),
        REPLY_OF("004 OK\r\n\r\n" ROW("\1", "\2") ROW("\2", "\3")),
        {NULL, 0, 0}};
    static SERVER server;
    FOURD *cnx = open_plain(&server, replies, 2);
    FOURD_RESULT *result;
    int i;

    for (i = 0; i < 2; i++) {
        CHECK(fourd_query(cnx, "SELECT") == NULL, "a failed row is an error");
        CHECK(fourd_errno64(cnx) == 1220, "the server's error is reported");
        CHECK(strstr(fourd_error(cnx), i == 0 ? "row 1" : "row 2") != NULL,
              "the failed row is named");
        result = fourd_query(cnx, "SELECT");
        REQUIRE(result != NULL, "the connection is usable after a failed row");
        CHECK(fourd_next_row(result) == 1 && long_at(result, 0) == 7,
              "row after a failed row");
        fourd_free_result(result);
    }

    result = fourd_query(cnx, "SELECT");
    REQUIRE(result != NULL, "first page");
    CHECK(fourd_next_row(result) == 1, "row of the first page");
    CHECK(fourd_next_row(result) == -1, "failed page");
    CHECK(fourd_errno64(cnx) == 1220 &&
              strstr(fourd_error(cnx), "row 3") != NULL,
          "error of the failed page");
    CHECK(fourd_next_row(result) == 1 && long_at(result, 0) == 2,
          "the page can be asked for again");
    fourd_free_result(result);
    fourd_free(cnx);
    server_stop(&server);
    CHECK(requests(&server, "CLOSE-STATEMENT") == 5,
          "failed statements are closed as well");
}

static void test_statements_are_closed(void)
{
    static const REPLY replies[] = {
        REPLY_OF(ONE_ROW("21")), REPLY_OF(ONE_ROW("22")),
        REPLY_OF(ONE_ROW("23")), REPLY_OF(UPDATED("24", "\5")),
        REPLY_OF("009 ERROR\r\nError-Code:1301\r\n"
                 "Error-Description:Failed to parse statement.\r\n\r\n"),
        {NULL, 0, 0}};
    static SERVER server;
    FOURD *cnx = open_plain(&server, replies, 100);
    FOURD_RESULT *first = fourd_query(cnx, "SELECT");
    FOURD_RESULT *second = fourd_query(cnx, "SELECT");
    FOURD_RESULT *third = fourd_query(cnx, "SELECT");

    REQUIRE(first != NULL && second != NULL && third != NULL, "queries");
    fourd_free_result(first);
    CHECK(fourd_close_statement(second) == FOURD_OK, "explicit close");
    CHECK(fourd_close_statement(second) == FOURD_OK, "closing twice is fine");
    CHECK(fourd_next_row(second) == 1 && long_at(second, 0) == 7,
          "rows remain readable after the close");
    fourd_free_result(second);

    CHECK(fourd_exec(cnx, "UPDATE") == FOURD_OK, "fourd_exec");
    CHECK(fourd_affected_rows(cnx) == 5, "affected rows after the close");
    CHECK(fourd_exec(cnx, "bad") == FOURD_ERROR, "failed fourd_exec");
    fourd_free_result(third);
    CHECK(fourd_errno64(cnx) == 1301 &&
              strcmp(fourd_error(cnx), "Failed to parse statement.") == 0,
          "freeing a result keeps the last error");
    fourd_free(cnx);
    server_stop(&server);
    CHECK(requests(&server, "CLOSE-STATEMENT") == 4, "no statement is closed twice");
    CHECK(requests(&server, "STATEMENT-ID:21\r\n") == 1, "closed by free");
    CHECK(requests(&server, "STATEMENT-ID:22\r\n") == 1, "closed by the caller");
    CHECK(requests(&server, "STATEMENT-ID:23\r\n") == 1, "closed out of order");
    CHECK(requests(&server, "STATEMENT-ID:24\r\n") == 1, "closed by fourd_exec");
}

static void test_results_outlive_the_connection(void)
{
    static const REPLY one[] = {REPLY_OF(ONE_ROW("31")), {NULL, 0, 0}};
    static const REPLY two[] = {REPLY_OF(ONE_ROW("32")), {NULL, 0, 0}};
    static SERVER server;
    FOURD *cnx = open_plain(&server, one, 100);
    FOURD_RESULT *old = fourd_query(cnx, "SELECT");
    FOURD_RESULT *result;

    REQUIRE(old != NULL, "query");
    fourd_close(cnx);
    server_stop(&server);

    /* A second session, which knows nothing of the first one's statements. */
    REQUIRE(server_start(&server, two, 0) == 0, "listen");
    REQUIRE(fourd_connect(cnx, "127.0.0.1", "Designer", "", NULL,
                          server.port) == FOURD_OK,
            "reconnect");
    fourd_free_result(old);
    result = fourd_query(cnx, "SELECT");
    REQUIRE(result != NULL, "query after reconnecting");
    fourd_free(cnx);
    server_stop(&server);
    CHECK(requests(&server, "CLOSE-STATEMENT") == 0,
          "statements of an earlier session are left alone");
    CHECK(fourd_next_row(result) == 1 && long_at(result, 0) == 7,
          "a result can be read after its connection is freed");
    CHECK(fourd_next_row(result) != 1, "end of the orphaned result");
    fourd_free_result(result);
}

static void test_free_after_connection_loss(void)
{
    static const REPLY good[] = {REPLY_OF(ONE_ROW("41")), {NULL, 0, 0}};
    static const REPLY garbage[] = {
        REPLY_OF(ONE_ROW("42")),
        REPLY_OF(HEAD("43", "Result-Set", "2", "2", "VK_LONG", " Y") "??????"),
        {NULL, 0, 0}};
    static SERVER server;
    FOURD *cnx;
    FOURD_RESULT *result;

    server.hang_up = 1;
    cnx = open_plain(&server, good, 100);
    result = fourd_query(cnx, "SELECT");
    REQUIRE(result != NULL, "query");
    server_stop(&server);
    fourd_free_result(result); /* must neither block nor raise SIGPIPE */
    fourd_socket_disconnect(cnx);
    fourd_free(cnx);
    server.hang_up = 0;

    /* Out of step: the reply to a close would not be recognised. */
    cnx = open_plain(&server, garbage, 100);
    result = fourd_query(cnx, "SELECT");
    REQUIRE(result != NULL, "query");
    CHECK(fourd_query(cnx, "SELECT") == NULL, "garbage is an error");
    CHECK(fourd_errno64(cnx) == -1, "and one of the library's own");
    fourd_free_result(result);
    fourd_socket_disconnect(cnx);
    fourd_free(cnx);
    server_stop(&server);
    CHECK(requests(&server, "CLOSE-STATEMENT") == 0,
          "nothing is sent while out of step");
}

/* Nobody listens: this is reported at once, not after the time limit. */
static void test_refused_connection(void)
{
    FOURD *cnx = fourd_init();
    FOURD_OPTIONS options;
    struct sockaddr_in address;
    socklen_t size = sizeof(address);
    SOCKET fd = socket(AF_INET, SOCK_STREAM, 0);
    time_t start;

    REQUIRE(cnx != NULL && fd != INVALID_SOCKET, "init");
    /* Bound but not listening, so that nobody else can take the port. */
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    REQUIRE(bind(fd, (struct sockaddr *)&address, size) == 0 &&
                getsockname(fd, (struct sockaddr *)&address, &size) == 0,
            "bind");
    fourd_options_init(&options);
    options.connect_timeout_ms = 30000;
    start = time(NULL);
    CHECK(fourd_connect_ex(cnx, "127.0.0.1", "u", "p", NULL,
                           ntohs(address.sin_port), &options) == FOURD_ERROR,
          "a refused connection is an error");
    CHECK(time(NULL) - start < 15, "and is reported at once");
    CHECK(strstr(fourd_error(cnx), "cannot connect") != NULL,
          "refused connection message");
    fourd_free(cnx);
    closesocket(fd);
}

#if !defined(_WIN32)
/* A descriptor of FD_SETSIZE or more does not fit into an fd_set. */
static void test_many_open_files(void)
{
    static int files[FD_SETSIZE + 1];
    static SERVER server;
    struct rlimit limit;
    int count = 0;
    FOURD *cnx;

    REQUIRE(getrlimit(RLIMIT_NOFILE, &limit) == 0, "getrlimit");
    if (limit.rlim_cur < FD_SETSIZE + 64) {
        limit.rlim_cur = FD_SETSIZE + 64;
        REQUIRE(setrlimit(RLIMIT_NOFILE, &limit) == 0, "setrlimit");
    }
    do {
        files[count] = open("/dev/null", O_RDONLY);
        REQUIRE(files[count] >= 0, "open");
    } while (files[count++] < FD_SETSIZE);

    cnx = open_plain(&server, NULL, 0);
    CHECK(cnx->socket > FD_SETSIZE, "the socket has a large descriptor");
    fourd_free(cnx);
    server_stop(&server);
    while (count > 0)
        close(files[--count]);
}
#endif

static void test_login_timeout(void)
{
    static const REPLY slow[] = {LATE_REPLY_OF(ONE_ROW("51"), 700),
                                 {NULL, 0, 0}};
    static SERVER server;
    FOURD *cnx = fourd_init();
    FOURD_OPTIONS options;
    FOURD_RESULT *result;
    time_t start = time(NULL);

    REQUIRE(cnx != NULL, "fourd_init");
    fourd_options_init(&options);
    options.connect_timeout_ms = 300;
    server.silent = 1;
    REQUIRE(server_start(&server, NULL, 0) == 0, "listen");
    CHECK(fourd_connect_ex(cnx, "127.0.0.1", "u", "p", NULL, server.port,
                           &options) == FOURD_ERROR,
          "a silent server is an error");
    CHECK(time(NULL) - start < 10, "and is given up on in time");
    CHECK(strstr(fourd_error(cnx), "timed out") != NULL, "timeout message");
    server_stop(&server);
    server.silent = 0;

    REQUIRE(server_start(&server, slow, 0) == 0, "listen");
    REQUIRE(fourd_connect_ex(cnx, "127.0.0.1", "u", "p", NULL, server.port,
                             &options) == FOURD_OK,
            "connect after a timeout");
    result = fourd_query(cnx, "SELECT");
    CHECK(result != NULL, "the timeout does not apply to queries");
    fourd_free_result(result);
    fourd_free(cnx);
    server_stop(&server);
}

static void test_options_are_copied(void)
{
    static SERVER server;
    FOURD *cnx = fourd_init();
    FOURD_OPTIONS options;
    const FOURD_OPTIONS *kept;
    char strings[5][16] = {"ca.pem", "cert.pem", "key.pem", "sql.test", "12.0"};

    REQUIRE(cnx != NULL && server_start(&server, NULL, 0) == 0, "listen");
    fourd_options_init(&options);
    options.tls_ca_file = strings[0];
    options.tls_cert_file = strings[1];
    options.tls_key_file = strings[2];
    options.tls_hostname = strings[3];
    options.protocol_version = strings[4];
    REQUIRE(fourd_connect_ex(cnx, "127.0.0.1", "u", "p", NULL, server.port,
                             &options) == FOURD_OK,
            "connect");
    memset(strings, 'x', sizeof(strings));
    kept = &fourd_internal(cnx)->options;
    CHECK(strcmp(kept->tls_ca_file, "ca.pem") == 0, "CA file is copied");
    CHECK(strcmp(kept->tls_cert_file, "cert.pem") == 0, "certificate is copied");
    CHECK(strcmp(kept->tls_key_file, "key.pem") == 0, "key file is copied");
    CHECK(strcmp(kept->tls_hostname, "sql.test") == 0, "host name is copied");
    CHECK(strcmp(kept->protocol_version, "12.0") == 0, "version is copied");
    fourd_free(cnx);
    server_stop(&server);
}

#define SEVERAL(id, n, types, columns, rows, wire_types, updateable, sent)     \
    "002 OK\r\nStatement-ID:" id "\r\nCommand-Count:" n "\r\nResult-Type:"     \
    types " \r\nColumn-Count:" columns " \r\nRow-Count:" rows                  \
    " \r\nColumn-Types:" wire_types " \r\nColumn-Updateability:" updateable    \
    "\r\nRow-Count-Sent:" sent "\r\n"

static void test_several_statements(void)
{
    static const REPLY replies[] = {
        /* INSERT; SELECT id: one row now, two more on request */
        REPLY_OF(SEVERAL("61", "2", "Update-Count Result-Set", "1 1", "1 3",
                         "VK_LONG8 VK_LONG", " Y", "1") "\r\n" ROW("\0", "\1")),
        REPLY_OF("003 OK\r\n\r\n" ROW("\1", "\2") ROW("\2", "\3")),
        /* SELECT id; SELECT name, id */
        REPLY_OF(SEVERAL("62", "2", "Result-Set Result-Set", "1 2", "2 2",
                         "VK_LONG VK_STRING VK_LONG", " Y Y Y", "2")
                 "Column-Aliases-Base64:W0lEXSBbTkFNRV0gW0lEXSA=\r\n\r\n"
                 "1\0\0\0\0" "0" "1\1\0\0\0" "1\1\0\0\0" "0" "1\2\0\0\0"),
        /* SELECT id (4 rows); SELECT id + 0 (2 rows) */
        REPLY_OF(SEVERAL("63", "2", "Result-Set Result-Set", "1 1", "4 2",
                         "VK_LONG VK_LONG8", " Y N", "4") "\r\n"
                 "1\10\0\0\0\0\0\0\0" "1\11\0\0\0\0\0\0\0" NO_MORE_ROWS),
        /* SELECT id (4 rows); SELECT id (none) */
        REPLY_OF(SEVERAL("64", "2", "Result-Set Result-Set", "1 1", "4 0",
                         "VK_LONG VK_LONG", " Y Y", "4") "\r\n" NO_MORE_ROWS),
        /* SELECT id (2 rows); UPDATE */
        REPLY_OF(SEVERAL("65", "2", "Result-Set Update-Count", "1 1", "2 1",
                         "VK_LONG VK_LONG8", " Y", "2") "\r\n"
                 "\2\0\0\0\0\0\0\0" "\2\0\0\0\0\0\0\0"),
        /* SELECT id (none); UPDATE */
        REPLY_OF(SEVERAL("66", "2", "Result-Set Update-Count", "1 1", "0 1",
                         "VK_LONG VK_LONG8", " Y", "0") "\r\n"),
        REPLY_OF(ONE_ROW("67")),
        /* the header describes one statement less than it announces */
        REPLY_OF(SEVERAL("68", "3", "Result-Set Result-Set", "1 1", "1 1",
                         "VK_LONG VK_LONG", " Y Y", "1") "\r\n" ROW("\0", "\1")),
        {NULL, 0, 0}};
    static SERVER server;
    FOURD *cnx = open_plain(&server, replies, 100);
    FOURD_RESULT *result;
    FOURD_LONG8 *value;
    int i;

    result = fourd_query(cnx, "INSERT; SELECT");
    REQUIRE(result != NULL, "INSERT; SELECT");
    CHECK(result->resultType == RESULT_SET && fourd_num_rows(result) == 3 &&
              fourd_get_column_type(result, 0) == VK_LONG,
          "the result is that of the last statement");
    for (i = 1; i <= 3; i++)
        CHECK(fourd_next_row(result) == 1 && long_at(result, 0) == i,
              "rows of the last statement");
    CHECK(fourd_next_row(result) == 0, "end of rows");
    fourd_free_result(result);

    result = fourd_query(cnx, "SELECT id; SELECT name, id");
    REQUIRE(result != NULL, "SELECT; SELECT");
    CHECK(fourd_num_columns(result) == 2 &&
              fourd_get_column_type(result, 0) == VK_STRING &&
              strcmp(fourd_get_column_name(result, 0), "NAME") == 0 &&
              strcmp(fourd_get_column_name(result, 1), "ID") == 0,
          "columns of the last statement");
    CHECK(fourd_next_row(result) == 1 && fourd_field_is_null(result, 0) &&
              long_at(result, 1) == 1,
          "first row");
    CHECK(fourd_next_row(result) == 1 && long_at(result, 1) == 2, "second row");
    fourd_free_result(result);

    result = fourd_query(cnx, "SELECT id; SELECT id + 0");
    REQUIRE(result != NULL, "fewer rows in the last statement");
    CHECK(fourd_num_rows(result) == 2, "row count of the last statement");
    CHECK(fourd_next_row(result) == 1 && fourd_next_row(result) == 1, "rows");
    value = fourd_field_long8(result, 0);
    CHECK(value != NULL && *value == 9, "last row");
    CHECK(fourd_next_row(result) == 0, "end of rows");
    fourd_free_result(result);

    result = fourd_query(cnx, "SELECT id; SELECT id");
    REQUIRE(result != NULL, "no rows in the last statement");
    CHECK(fourd_next_row(result) == 0, "no rows");
    fourd_free_result(result);

    CHECK(fourd_exec(cnx, "SELECT; UPDATE") == FOURD_OK, "SELECT; UPDATE");
    CHECK(fourd_affected_rows(cnx) == 2, "the repeated count is not added up");
    CHECK(fourd_exec(cnx, "SELECT; UPDATE") == FOURD_OK, "empty SELECT; UPDATE");
    CHECK(fourd_affected_rows(cnx) == -1, "4D sends no count");

    result = fourd_query(cnx, "SELECT");
    CHECK(result != NULL && fourd_next_row(result) == 1 &&
              long_at(result, 0) == 7,
          "the connection is still in step");
    fourd_free_result(result);

    CHECK(fourd_query(cnx, "SELECT; SELECT; SELECT") == NULL &&
              strstr(fourd_error(cnx), "closed") != NULL && !cnx->connected,
          "an inconsistent header ends the connection");
    fourd_free(cnx);
    server_stop(&server);
    CHECK(requests(&server, "CLOSE-STATEMENT") == 7, "each query is closed once");
}

#ifdef FOURD_WITH_TLS
#  define CERT_FILE "fourd_test_cert.pem"
#  define BOTH_FILE "fourd_test_both.pem"

/* A self-signed certificate, which serves as its own CA. */
static SSL_CTX *make_server_context(const char *names)
{
    EVP_PKEY *key = EVP_RSA_gen(2048);
    X509 *certificate = X509_new();
    X509_NAME *name = X509_NAME_new();
    X509_EXTENSION *extension;
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    BIO *file;

    REQUIRE(key != NULL && certificate != NULL && name != NULL && ctx != NULL,
            "certificate");
    X509_set_version(certificate, 2);
    ASN1_INTEGER_set(X509_get_serialNumber(certificate), 1);
    X509_gmtime_adj(X509_getm_notBefore(certificate), -3600);
    X509_gmtime_adj(X509_getm_notAfter(certificate), 3600);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                               (const unsigned char *)"lib4d_sql test", -1, -1,
                               0);
    X509_set_subject_name(certificate, name);
    X509_set_issuer_name(certificate, name);
    X509_set_pubkey(certificate, key);
    extension = X509V3_EXT_conf_nid(NULL, NULL, NID_subject_alt_name, names);
    REQUIRE(extension != NULL &&
                X509_add_ext(certificate, extension, -1) == 1 &&
                X509_sign(certificate, key, EVP_sha256()) > 0,
            "sign the certificate");
    X509_EXTENSION_free(extension);

    file = BIO_new_file(CERT_FILE, "w");
    REQUIRE(file != NULL && PEM_write_bio_X509(file, certificate) == 1,
            "write the certificate");
    BIO_free(file);
    file = BIO_new_file(BOTH_FILE, "w");
    REQUIRE(file != NULL && PEM_write_bio_X509(file, certificate) == 1 &&
                PEM_write_bio_PrivateKey(file, key, NULL, NULL, 0, NULL,
                                         NULL) == 1,
            "write the certificate and key");
    BIO_free(file);

    REQUIRE(SSL_CTX_use_certificate(ctx, certificate) == 1 &&
                SSL_CTX_use_PrivateKey(ctx, key) == 1 &&
                SSL_CTX_load_verify_locations(ctx, CERT_FILE, NULL) == 1,
            "server context");
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL); /* ask, do not insist */
    X509_NAME_free(name);
    X509_free(certificate);
    EVP_PKEY_free(key);
    return ctx;
}

static int connect_tls(SSL_CTX *ctx, const char *host, FOURD_OPTIONS *options,
                       char *error, int *certificate_seen)
{
    static SERVER server;
    FOURD *cnx = fourd_init();
    int status;

    REQUIRE(cnx != NULL, "fourd_init");
    server.tls_ctx = ctx;
    server.peer_sent_certificate = 0;
    if (server_start(&server, NULL, strchr(host, ':') != NULL) != 0) {
        fourd_free(cnx);
        return -1;
    }
    options->connect_timeout_ms = 5000;
    status = fourd_connect_ex(cnx, host, "u", "p", NULL, server.port, options);
    snprintf(error, 512, "%s", fourd_error(cnx));
    CHECK(status != FOURD_OK || fourd_is_tls_active(cnx), "TLS is active");
    fourd_free(cnx);
    server_stop(&server);
    if (certificate_seen != NULL)
        *certificate_seen = server.peer_sent_certificate;
    return status;
}

static void test_address_verification(void)
{
    static const struct {
        const char *names;
        const char *host;
        const char *override;
        int expected;
    } cases[] = {
        {"IP:127.0.0.1,IP:::1,DNS:localhost", "127.0.0.1", NULL, FOURD_OK},
        {"IP:127.0.0.1,IP:::1,DNS:localhost", "::1", NULL, FOURD_OK},
        {"IP:127.0.0.1,IP:::1,DNS:localhost", "127.0.0.1", "0:0:0:0:0:0:0:1",
         FOURD_OK},
        {"IP:127.0.0.1,IP:::1,DNS:localhost", "127.0.0.1", "localhost",
         FOURD_OK},
        {"IP:127.0.0.1,IP:::1,DNS:localhost", "127.0.0.1", "192.0.2.1",
         FOURD_ERROR},
        {"IP:127.0.0.1,IP:::1,DNS:localhost", "127.0.0.1", "other.test",
         FOURD_ERROR},
        {"IP:192.0.2.1,DNS:localhost", "127.0.0.1", NULL, FOURD_ERROR},
    };
    char error[512];
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        SSL_CTX *ctx = make_server_context(cases[i].names);
        FOURD_OPTIONS options;
        int status;

        fourd_options_init(&options);
        options.tls_mode = FOURD_TLS_VERIFY_FULL;
        options.tls_ca_file = CERT_FILE;
        options.tls_hostname = cases[i].override;
        status = connect_tls(ctx, cases[i].host, &options, error, NULL);
        SSL_CTX_free(ctx);
        if (status == -1) {
            printf("skipped: cannot listen on %s\n", cases[i].host);
            continue;
        }
        if (status != cases[i].expected) {
            fprintf(stderr, "FAIL: verify_full case %d: %s\n", (int)i, error);
            failures++;
        }
    }
}

static void test_client_certificate(void)
{
    SSL_CTX *ctx = make_server_context("IP:127.0.0.1");
    FOURD_OPTIONS options;
    char error[512];
    int seen = 0;

    fourd_options_init(&options);
    options.tls_mode = FOURD_TLS_REQUIRED;
    options.tls_cert_file = BOTH_FILE;
    CHECK(connect_tls(ctx, "127.0.0.1", &options, error, &seen) == FOURD_OK,
          "the key may be in the certificate file");
    CHECK(seen, "the client certificate is sent");

    options.tls_cert_file = CERT_FILE;
    CHECK(connect_tls(ctx, "127.0.0.1", &options, error, NULL) == FOURD_ERROR,
          "a certificate without a key is an error");
    CHECK(strstr(error, "tls_key_file") != NULL && strstr(error, CERT_FILE),
          "the error says what is missing");

    options.tls_key_file = BOTH_FILE;
    CHECK(connect_tls(ctx, "127.0.0.1", &options, error, NULL) == FOURD_OK,
          "separate certificate and key files");
    SSL_CTX_free(ctx);
}

static void test_tls_login_timeout(void)
{
    static SERVER server;
    SSL_CTX *ctx = make_server_context("IP:127.0.0.1");
    FOURD *cnx = fourd_init();
    FOURD_OPTIONS options;

    REQUIRE(cnx != NULL, "fourd_init");
    server.tls_ctx = ctx;
    server.silent = 1;
    REQUIRE(server_start(&server, NULL, 0) == 0, "listen");
    fourd_options_init(&options);
    options.tls_mode = FOURD_TLS_REQUIRED;
    options.connect_timeout_ms = 1000;
    CHECK(fourd_connect_ex(cnx, "127.0.0.1", "u", "p", NULL, server.port,
                           &options) == FOURD_ERROR &&
              strstr(fourd_error(cnx), "timed out") != NULL,
          "a silent TLS server is given up on");
    fourd_free(cnx);
    server_stop(&server);
    SSL_CTX_free(ctx);
}
#endif

static const struct {
    const char *name;
    void (*run)(void);
} tests[] = {
    {"image_types", test_image_types},
    {"failed_row", test_failed_row},
    {"statements_are_closed", test_statements_are_closed},
    {"results_outlive_the_connection", test_results_outlive_the_connection},
    {"free_after_connection_loss", test_free_after_connection_loss},
    {"refused_connection", test_refused_connection},
#if !defined(_WIN32)
    {"many_open_files", test_many_open_files},
#endif
    {"login_timeout", test_login_timeout},
    {"options_are_copied", test_options_are_copied},
    {"several_statements", test_several_statements},
#ifdef FOURD_WITH_TLS
    {"address_verification", test_address_verification},
    {"client_certificate", test_client_certificate},
    {"tls_login_timeout", test_tls_login_timeout},
#endif
};

/* Runs all tests, or only the one named on the command line. */
int main(int argc, char **argv)
{
    size_t i;
#if defined(_WIN32)
    WSADATA data;

    WSAStartup(MAKEWORD(2, 2), &data);
#endif
    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        if (argc < 2 || strcmp(argv[1], tests[i].name) == 0)
            tests[i].run();
    }
#ifdef FOURD_WITH_TLS
    remove(CERT_FILE);
    remove(BOTH_FILE);
#endif

    if (failures != 0) {
        fprintf(stderr, "%d protocol test(s) failed\n", failures);
        return 1;
    }
    printf("all protocol tests passed\n");
    return 0;
}
