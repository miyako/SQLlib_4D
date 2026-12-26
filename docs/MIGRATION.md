---
title: Migrating from 1.x
permalink: /migration/
---

# Migrating from 1.x

Version 2.0 keeps the names of most legacy functions but changes the result
and statement ownership model, the connection entry point and the build
system. This guide lists the changes that need source updates.

## Build system

The old `Makefile` in the repository root and `lib4d_sql/Makefile` are gone.
Use CMake. The public header is now only
[`lib4d_sql/fourd.h`](../lib4d_sql/fourd.h); the duplicate include copy was
removed.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix /usr/local
```

## Connections

Use `fourd_init()` / `fourd_connect_ex()` for new code:

```c
FOURD *cnx = fourd_init();
FOURD_OPTIONS options;

fourd_options_init(&options);
options.connect_timeout_ms = 10000;
options.fetch_page_size = 50;

if (fourd_connect_ex(cnx, host, user, password, NULL, port, &options) != FOURD_OK)
    ...
```

`fourd_connect()` remains available with the old signature. The `base`
argument is ignored by the 4D SQL protocol.

## Results and statements

`FOURD_RESULT` and `FOURD_STATEMENT` are still public structs for source
compatibility, but they are allocated internally. Do not `free()` or
stack-allocate them.

- Replace manual result cleanup with `fourd_free_result(result)`.
- Replace manual statement cleanup with `fourd_free_statement(stmt)`.
- Use `fourd_query()` for SELECT and result-returning statements.
- Use `fourd_exec()` for statements where only the affected count matters.

The internal layout changed, so binaries built against a 1.x header must be
recompiled. Source code that treats result structures as opaque should port
with only cleanup and connection changes.

## Errors

`fourd_errno()` still returns an `int` when the code fits. Use
`fourd_errno64()` for the complete server code and `fourd_sqlstate()` for a
SQLSTATE when the server provides one. `fourd_error()` always returns a
human-readable string (empty on success).

## Types

- The wire type for a 4D object field is exposed as `VK_BLOB_OBJ`, with the
  alias `VK_OBJECT`.
- `VK_TIME` is 4D's **Date** in query results; `VK_TIMESTAMP` is 4D's
  **Time**. This reflects the historical wire names.
- Parameter binding accepts `VK_TIMESTAMP` and translates it to `VK_TIME` on
  the wire. Earlier integrations that manually worked around error `3006`
  can pass the natural type.
- Binding `VK_IMAGE` or `VK_BLOB_OBJ` now fails locally. Use a `VK_BLOB` value
  or a SQL expression instead.

## Removed files

- `lib4d_sql/fourd_result.c`
- `lib4d_sql/fourd_type.h`
- `lib4d_sql/include/fourd.h`
- root and library `Makefile`
- `testLib4d/` tests (replaced by `tests/`)
- pre-built HTML and ODT documentation (replaced by Markdown and the site)

The choice of licences is unchanged. If you redistribute the library,
preserve the notices in `lib4d_sql/LICENSE` and `lib4d_sql/licenses/`.
