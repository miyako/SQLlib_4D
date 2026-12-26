# SQLlib_4D (lib4d_sql)

[![CI](https://github.com/miyako/SQLlib_4D/actions/workflows/ci.yml/badge.svg)](https://github.com/miyako/SQLlib_4D/actions/workflows/ci.yml)
[![Release](https://github.com/miyako/SQLlib_4D/actions/workflows/release.yml/badge.svg)](https://github.com/miyako/SQLlib_4D/actions/workflows/release.yml)
[![Docs](https://img.shields.io/badge/docs-online-2ea44f.svg)](https://miyako.github.io/SQLlib_4D/)

A small, portable C client for the **4D SQL server** wire protocol.

`lib4d_sql` connects directly to a running 4D SQL server over TCP, speaks the
native 4D SQL protocol, and exposes result sets as simple C values. It was
originally written for the [PDO_4D PHP driver](https://pecl.php.net/package/PDO_4D)
and has been modernised for current 4D releases.

> Version 2.0 is a source-breaking maintenance release. See
> [MIGRATION.md](docs/MIGRATION.md) before upgrading existing integrations.

## Features

- Direct connection to 4D's SQL server (default port `19812`).
- Text protocol with prepared statements and typed parameters.
- Typed field accessors for 4D dates, times, numbers, strings, pictures,
  BLOBs and JSON-encoded object fields.
- Future-typed results (`VK_BLOB_OBJ`) without losing the raw payload.
- Server-side pagination with a configurable first page size.
- Optional TLS, with libpq-style `sslmode` levels:
  `disabled`, `preferred`, `required`, `verify_ca`, `verify_full`.
- Windows, macOS and Linux support, including universal macOS builds.
- CMake, pkg-config and CMake package exports.
- Unit tests and a live integration test suite.

## Quick start

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix "$HOME/.local"
```

If OpenSSL is installed in a non-standard location:

```sh
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/openssl@4
```

Run a query:

```c
#include <fourd.h>
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    FOURD *cnx = fourd_init();
    FOURD_RESULT *result;
    char *text = NULL;
    int length = 0;

    if (fourd_connect(cnx, "127.0.0.1", "Designer", "",
                      NULL, FOURD_DEFAULT_PORT) != FOURD_OK) {
        fprintf(stderr, "%s\n", fourd_error(cnx));
        fourd_free(cnx);
        return 1;
    }

    result = fourd_query(cnx, "SELECT ID, name FROM Customers ORDER BY ID");
    while (result != NULL && fourd_next_row(result) == 1) {
        if (fourd_field_to_utf8(result, 1, &text, &length)) {
            printf("%lld\t%s\n", (long long)*fourd_field_long(result, 0), text);
            free(text);
        }
    }

    fourd_free_result(result);
    fourd_free(cnx);
    return 0;
}
```

See [examples/query.c](examples/query.c) and
[examples/params.c](examples/params.c) for complete programs.

## TLS

```c
FOURD_OPTIONS options;

fourd_options_init(&options);
options.tls_mode = FOURD_TLS_VERIFY_FULL;
options.tls_ca_file = "/etc/ssl/certs/my-4d-server-ca.pem";
/* options.tls_hostname = "sql.example.com"; // optional SNI override */

if (fourd_connect_ex(cnx, "sql.example.com", user, password,
                     NULL, 19812, &options) != FOURD_OK) {
    fprintf(stderr, "%s\n", fourd_error(cnx));
}
```

*Required* means TLS without certificate verification. *Verify full* verifies
both the chain and the host name. See [docs/TLS.md](docs/TLS.md) for server
setup and certificate details.

## Documentation

- [Feature site](https://miyako.github.io/SQLlib_4D/)
- [API reference](docs/API.md)
- [Wire protocol notes](docs/PROTOCOL.md)
- [Building and packaging](docs/BUILDING.md)
- [Testing against 4D](docs/TESTING.md)
- [TLS configuration](docs/TLS.md)
- [Migration from 1.x](docs/MIGRATION.md)
- [Changelog](CHANGELOG.md)

## Supported values

| 4D SQL type | C accessor | Notes |
| --- | --- | --- |
| `VK_BOOLEAN`, `VK_BYTE`, `VK_WORD` | `fourd_field_boolean`, integer accessors | `boolean` and small integers |
| `VK_LONG` | `fourd_field_long` | 32-bit integer |
| `VK_LONG8`, `VK_DURATION` | `fourd_field_long8`, `fourd_field_duration` | duration is milliseconds |
| `VK_REAL`, `VK_FLOAT` | `fourd_field_real`, `fourd_field` | floating point |
| `VK_TIME` | `fourd_field_timestamp` | 4D **Date** value (historical name) |
| `VK_TIMESTAMP` | `fourd_field_timestamp` | 4D **Time** value in query results |
| `VK_STRING`, `VK_TEXT` | `fourd_field_string`, `fourd_field_to_utf8` | UTF-16LE on the wire |
| `VK_BLOB`, `VK_IMAGE` | `fourd_field_blob` | raw bytes |
| `VK_BLOB_OBJ` | `fourd_field_blob` | opaque 4D object encoding; use SQL `CAST(... AS VARCHAR)` for JSON |

### Known limitations

- 4D's SQL engine does not accept `IMAGE` or object-field values as bound
  parameters. The library rejects these bindings locally instead of sending a
  request that would hang the server.
- `VK_TIMESTAMP` parameters are sent using the `VK_TIME` type token because 4D
  rejects the former with error `3006`. The C API still accepts
  `VK_TIMESTAMP`; the translation is automatic.
- Object fields are returned as opaque bytes. Serialising them to JSON is a
  server-side operation (`CAST` or JSON functions).
- The optional `base` argument to `fourd_connect` is retained for source
  compatibility but is not used by the 4D SQL protocol.

## Releases

Signed libraries are attached to tagged GitHub releases:

- macOS universal (`arm64` + `x86_64`) — Developer ID signed and notarized.
- Windows x64 — Authenticode signed through the 4D Windows signing service.
- Linux x64 and Linux arm64.

SHA-256 checksums are published with each release.

## License

The library is available under the same choice of licences as the original
project: PHP 3.0.1, Apache 2.0, LGPL 3.0, GPL 3.0 or BSD. See
[lib4d_sql/LICENSE](lib4d_sql/LICENSE) and [lib4d_sql/licenses](lib4d_sql/licenses).
Documentation is Creative Commons. The base64 helper retains its PHP licence.
OpenSSL is used for TLS and is licensed under Apache 2.0; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
