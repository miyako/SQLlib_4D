# Changelog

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
