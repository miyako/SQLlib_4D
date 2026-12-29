---
title: API reference
permalink: /api/
---

# API reference

All declarations are in [`fourd.h`](../lib4d_sql/fourd.h). The header is
C99-compatible and the public functions have C linkage when compiled as C++.
Unless stated otherwise, a function returns `FOURD_OK` (0) or `FOURD_ERROR` (1).

## Lifecycle and connection

```c
FOURD *fourd_init(void);
int fourd_connect(FOURD *cnx, const char *host, const char *user,
                  const char *password, const char *base, unsigned int port);
int fourd_connect_ex(FOURD *cnx, const char *host, const char *user,
                     const char *password, const char *base,
                     unsigned int port, const FOURD_OPTIONS *options);
int fourd_close(FOURD *cnx);
void fourd_free(FOURD *cnx);
```

`fourd_init()` allocates a connection object. Pass the same object to
`fourd_connect*()`. `port == 0` selects `FOURD_DEFAULT_PORT`. The `base`
argument is accepted for source compatibility and ignored by the 4D SQL
protocol.

`fourd_close()` logs out, closes the socket and clears error state while
keeping the object reusable. `fourd_free()` closes (if necessary) and frees
the object, including buffers and TLS state.

`fourd_connect()` uses the default options. For timeouts, pagination and TLS,
use `fourd_connect_ex()`:

```c
FOURD_OPTIONS options;
fourd_options_init(&options);
options.connect_timeout_ms = 5000;
options.fetch_page_size = 50;
options.tls_mode = FOURD_TLS_VERIFY_FULL;
options.tls_ca_file = "ca.pem";
```

`fourd_options_init()` sets all fields to zero, which selects the documented
defaults. The strings in `FOURD_OPTIONS` are borrowed for the duration of the
connect call; the library copies them.

`connect_timeout_ms` limits each step of connecting: opening the socket, the
TLS handshake and the reply to the login. It does not apply to queries.

### TLS modes

| Mode | Behaviour |
| --- | --- |
| `FOURD_TLS_DISABLED` | Plain TCP only. |
| `FOURD_TLS_PREFERRED` | Try TLS; if the handshake fails, reconnect in plain text. |
| `FOURD_TLS_REQUIRED` | TLS without certificate verification. |
| `FOURD_TLS_VERIFY_CA` | Verify the server certificate chain against `tls_ca_file` or the system roots. |
| `FOURD_TLS_VERIFY_FULL` | Verify the chain and the certificate host name. |

`tls_hostname` overrides the name used for SNI and host-name verification.
This is useful when connecting to an IP address whose certificate names a
DNS host. `tls_cert_file` and `tls_key_file` configure an optional client
certificate; without `tls_key_file`, the key is read from `tls_cert_file`.

`fourd_is_tls_active(cnx)` returns non-zero once TLS has been negotiated.

## Errors

```c
int fourd_errno(FOURD *cnx);           /* legacy int code, -1 on overflow */
FOURD_LONG8 fourd_errno64(FOURD *cnx); /* full error code */
const char *fourd_error(FOURD *cnx);   /* human-readable message */
const char *fourd_sqlstate(FOURD *cnx);
```

A successful call sets the error code to zero and SQLSTATE to `00000`.
Server errors that include a SQLSTATE populate it; transport errors have a
descriptive message and no SQL-compatible state.

A connection can be reused after a failed SQL statement. A failed TLS or
login step closes the socket.

## Executing SQL

```c
int fourd_exec(FOURD *cnx, const char *query);
FOURD_LONG8 fourd_affected_rows(FOURD *cnx);
FOURD_RESULT *fourd_query(FOURD *cnx, const char *query);
```

`fourd_query()` executes a statement and returns a result set. It returns
`NULL` on failure and fills the connection error state. Close the result with
`fourd_free_result()`; the prepared statement behind it is closed automatically.
This sends a request to the server, so a result must not be freed while another
thread uses its connection. `fourd_close_statement()` closes the statement
earlier; the rows received so far can still be read.

If the query holds several statements separated by `;`, 4D runs all of them and
the result is that of the last one. Do not rely on an error in one of them:
4D 21.2 was seen to crash when one of several statements is invalid.

For statements without a result set, `fourd_exec()` returns after the server
confirms the command and stores the affected row count:

```c
if (fourd_exec(cnx, "UPDATE Customers SET name='Ada' WHERE ID=1") == FOURD_OK)
    printf("%lld rows\n", (long long)fourd_affected_rows(cnx));
```

`fourd_affected_rows()` returns a negative value when no count is available.

## Reading results

```c
FOURD_LONG8 fourd_num_rows(FOURD_RESULT *result);
int fourd_next_row(FOURD_RESULT *result);
int fourd_num_columns(FOURD_RESULT *result);
const char *fourd_get_column_name(FOURD_RESULT *result, unsigned int col);
FOURD_TYPE fourd_get_column_type(FOURD_RESULT *result, unsigned int col);
```

`fourd_num_rows()` reports the total row count known to the server. Columns
are zero-based. `fourd_next_row()` returns `1` when a row is available, `0` at
end of result, and `-1` if the next page could not be fetched. The row index
is stored in `result->numRow` and is `-1` before the first row.

Rows are fetched in pages. The first page uses
`options.fetch_page_size`; later pages use the server's default page size.
Typed accessors refer to the current row and return `NULL` if there is no
current row, the column is out of range, the value is `NULL`, or the stored
wire type does not match the requested accessor.

```c
while (fourd_next_row(result) == 1) {
    if (!fourd_field_is_null(result, 1))
        printf("%s\n", fourd_field_to_utf8(...));
}
```

### Value accessors

| Accessor | Returns |
| --- | --- |
| `fourd_field` | Pointer to the raw cell payload in `FOURD_ELEMENT`. |
| `fourd_field_is_null` | 1 for SQL `NULL`, otherwise 0. |
| `fourd_field_boolean` | `FOURD_BOOLEAN *` |
| `fourd_field_long` | `FOURD_LONG *`; smaller integer types are converted to a scratch value. |
| `fourd_field_long8` | `FOURD_LONG8 *`; smaller integer types are converted. |
| `fourd_field_real` | `FOURD_REAL *` |
| `fourd_field_duration` | `FOURD_DURATION *` (milliseconds) |
| `fourd_field_timestamp` | `FOURD_TIMESTAMP *` |
| `fourd_field_string` | `FOURD_STRING *` (UTF-16LE) |
| `fourd_field_blob` | `FOURD_BLOB *` |

The returned pointers are owned by the result and remain valid until the
result is freed or its buffer is replaced by the next page.

`fourd_field_to_utf8()` converts a text value to a newly allocated, NUL-terminated
UTF-8 string. It returns `1` for a text value, `0` for `NULL` or a non-text
value, and leaves cleanup to the caller:

```c
char *text = NULL;
int length = 0;
if (fourd_field_to_utf8(result, 0, &text, &length)) {
    /* text includes an extra NUL; length is the UTF-8 byte count */
    free(text);
}
```

`fourd_field_to_string()` copies the UTF-16LE representation. Its `length`
is in code units. Embedded NUL characters are preserved.

The `FOURD_STRING` layout uses a signed `int32_t` length. Negative lengths on
the wire mean UTF-16LE code units (the normal case); non-negative lengths
mean UTF-8 bytes and are converted by the library. The returned value always
uses the `FOURD_STRING` layout.

### Column metadata

`result->row_type` contains the column count and an array of `FOURD_COLUMN`
values with the server-side type and name. `fourd_get_column_name()` returns
the decoded column alias. `fourd_get_column_type()` returns the wire type for
a result column.

## Prepared statements

```c
FOURD_STATEMENT *fourd_prepare_statement(FOURD *cnx, const char *query);
int fourd_bind_param(FOURD_STATEMENT *state, unsigned int numParam,
                     FOURD_TYPE type, void *val);
FOURD_RESULT *fourd_exec_statement(FOURD_STATEMENT *state);
void fourd_free_statement(FOURD_STATEMENT *state);
```

SQL parameters use `?` placeholders. Parameter indexes start at 0. Binding
copies the value from `val` into the statement's owned buffer, so the caller
may release or reuse the source after `fourd_bind_param()` returns. Call
`fourd_bind_param()` for every parameter before executing the statement.

```c
FOURD_STATEMENT *stmt = fourd_prepare_statement(
    cnx, "INSERT INTO Customers (name, balance) VALUES (?, ?)");
FOURD_STRING name;
FOURD_LONG8 balance = 1250;

name.length = 3;
name.data = (unsigned char *)u"Ada"; /* UTF-16LE, 3 code units */
fourd_bind_param(stmt, 0, VK_STRING, &name);
fourd_bind_param(stmt, 1, VK_LONG8, &balance);
FOURD_RESULT *result = fourd_exec_statement(stmt);
```

String parameters expect UTF-16LE code units. This is the representation
returned by the field accessors; use a conversion helper if your source text
is UTF-8.

### Parameter types

The full set of wire types is accepted, with these 4D-specific rules:

- `VK_TIMESTAMP` is accepted and sent as the `VK_TIME` wire token. This works
  around a 4D-side parameter-type check (`error 3006`).
- `VK_IMAGE` and `VK_BLOB_OBJ` are rejected before a request is sent. The 4D
  SQL server cannot bind pictures or object-field values.
- `VK_STRING` and `VK_TEXT` take a `FOURD_STRING`-compatible pointer.
- `VK_BLOB` takes a `FOURD_BLOB` pointer.

## Types and constants

| Constant | Value / meaning |
| --- | --- |
| `FOURD_VERSION_STRING` | `"2.0.1"` |
| `FOURD_DEFAULT_PORT` | `19812` |
| `FOURD_DEFAULT_CONNECT_TIMEOUT_MS` | `15000` |
| `FOURD_DEFAULT_FETCH_PAGE_SIZE` | `100` |
| `VK_TIME` | 4D Date in query results |
| `VK_TIMESTAMP` | 4D Time in query results (milliseconds) |
| `VK_DURATION` | Duration, milliseconds |
| `VK_BLOB_OBJ` / `VK_OBJECT` | 4D object field |

`typeFromString()` and `stringFromType()` translate wire type tokens.
`resultTypeFromString()` and `stringFromResultType()` do the same for
`update_count` and `result_set`.

## Memory and ownership rules

- A `FOURD` is owned by the caller and released with `fourd_free()`.
- A `FOURD_RESULT` returned by `fourd_query()` or `fourd_exec_statement()` is
  owned by the caller and released with `fourd_free_result()`.
- A result can be read and freed after its connection was closed or freed; only
  the rows received until then are available.
- A `FOURD_STATEMENT` returned by `fourd_prepare_statement()` is owned by the
  caller and released with `fourd_free_statement()`.
- `fourd_free_statement()` may be called while a result from that statement
  is still alive; the result retains the statement identifier needed for its
  cleanup.
- Strings returned by `fourd_field_to_utf8()` are allocated with `malloc` and
  must be released with `free()`.
