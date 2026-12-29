# Changelog

## 2.0.2 — 2026-12-30

The API and ABI are those of 2.0.0: replacing the library is enough.

### Fixed

- Connecting wrote past the end of an `fd_set` on the stack when the process had
  1024 or more files open (macOS and Linux). The library now uses `poll`.
- On Windows a refused connection was only reported after `connect_timeout_ms`.

## 2.0.1 — 2026-12-29

A bug-fix release. The API and ABI are those of 2.0.0: replacing the library is
enough. Some fixes change what callers see; those are marked **Note**.

### Fixed

- Pictures stored in another format than JPEG were returned as `NULL`, because
  the library asked for `jpg` only. It now asks for no format in particular and
  4D sends each picture as it is stored. **Note:** `VK_IMAGE` columns that used
  to be `NULL` can now hold PNG, SVG or any other format; check the first bytes
  if you expect JPEG. `DEFAULT_IMAGE_TYPE` is now an empty string.
- When 4D fails in the middle of a result, for instance because a record cannot
  be loaded (error 1220), that error is reported instead of `unexpected row
  status 0xff`, and the connection remains usable.
- `fourd_free_result` closes the statement on the server, as documented, and so
  does `fourd_exec`. Statements used to pile up until the end of the session.
  Calling `fourd_close_statement` first is still fine: nothing is closed twice,
  and closing a closed statement succeeds without asking the server. The last
  error is kept. **Note:** both functions now exchange a message with the
  server, so do not call `fourd_free_result` while another thread uses the same
  connection. Results can still be read and freed after their connection.
- Logging in is subject to `connect_timeout_ms`. A server that accepted the
  connection and never answered blocked `fourd_connect` for ever, with or
  without TLS. Queries still wait for as long as they need.
- `tls_cert_file` without `tls_key_file` passed a null file name to OpenSSL. The
  key is now looked for in the certificate file, and an error names the file if
  it has none.
- The strings in `FOURD_OPTIONS` are copied; the connection kept pointers to the
  caller's.
- The replies to queries with several statements (`INSERT ...; SELECT ...`) were
  misread. 4D runs all of them and sends the rows of the last one, which is now
  what the result describes. If the reply makes no sense the connection is
  closed. See [the protocol notes](docs/PROTOCOL.md#several-statements).
- The library no longer defines global names that belong to others. The shared
  library exports the public API only; the macOS build exported all of OpenSSL.
  In the static library `base64_encode` and `base64_decode` got a `fourd_`
  prefix, and `base64_decode_ex`, `strstrip`, `ZeroMemory`, `sprintf_s`,
  `_snprintf_s` and `_snprintf` are gone. None of them was in `fourd.h`.
- `FOURD_TLS_VERIFY_FULL` compares IPv4 and IPv6 addresses with the IP addresses
  in the certificate. They were taken for host names and never matched.
  **Note:** as usual for TLS clients, an address that a certificate has only as
  its common name or as a DNS name is no longer accepted.
- Sergiy Temnikov's name in the credits.

## 2.0.0 — 2026-12-26

### Added

- CMake build with shared/static libraries, install rules, CMake package
  exports and pkg-config metadata.
- Optional TLS (OpenSSL) with `disabled`, `preferred`, `required`,
  `verify_ca` and `verify_full` modes, CA and client-certificate options, and
  an optional TLS hostname override.
- Typed result accessors and `fourd_field_to_utf8` for UTF-16LE text.
- Prepared statements with typed parameters, including automatic usage of the
  wire token `VK_TIME` for `VK_TIMESTAMP` parameters.
- `VK_BLOB_OBJ` / `VK_OBJECT` for 4D object fields.
- Pagination support with configurable first page size.
- Unit tests and a live integration test suite.
- CMake-based CI and signed release workflows.

### Changed

- `FOURD_RESULT` and `FOURD_STATEMENT` are now allocated by the library and
  cleared with `fourd_free_result` / `fourd_free_statement`.
- `fourd_exec` returns immediately and reports the affected row count; use
  `fourd_query` for result sets.
- Error reporting adds `fourd_errno64` and `fourd_sqlstate`.
- Connection options moved to `FOURD_OPTIONS` and `fourd_connect_ex`.
- The old Makefiles and generated HTML/ODT documentation were removed in
  favour of CMake, Markdown and the documentation site.
- Binding `IMAGE` or object values is rejected locally with a clear error.

### Fixed

- Correctly frees a stack-allocated result inside `fourd_exec`.
- Exact type-token lookup no longer confuses `VK_LONG` with `VK_LONG8`.
- Connection state is reset cleanly after a failed operation.
- OpenSSL 4 build compatibility (no deprecated `SSL_set1_host`).
- Windows import/static library name collision.

### Removed

- Legacy `fourd_result.c`, `fourd_type.h`, old include copy and the
  `testLib4d` directory.
