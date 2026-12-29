---
title: Testing
permalink: /testing/
---

# Testing

## Unit tests

```sh
cmake -S . -B build -DFOURD_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The unit suite needs no server. It covers type-token mapping, exact matching
of `VK_LONG`/`VK_LONG8`, result-type parsing, UTF-16LE conversion and error
state initialisation.

The `protocol` test runs the client against a small server inside the test, which
plays back what 4D sends. It covers failing rows, closing of statements, queries
with several statements, timeouts, refused connections, connecting with more than
1024 open files, and TLS verification.
`build/fourd_test_protocol several_statements` runs a single test. The `symbols`
test checks with `nm` that the libraries define no global names but their own.
A new public function has to be added to `lib4d_sql/exports.txt`.

## Live integration tests

The live suite connects to a real 4D SQL server and exercises:

- connection login and error recovery;
- object-field access through `CAST(... AS VARCHAR)`;
- pagination with page size 3;
- every result column type used by the fixture;
- prepared INSERT/UPDATE/DELETE using ID 900001;
- BLOB round trips;
- timestamp, boolean, integer, real and string parameters;
- rejection of IMAGE and object parameter bindings;
- a record that fails to load, and queries with several statements;
- optional TLS handshake and `fourd_is_tls_active()`.

Start a 4D database with the fixture schema, enable SQL access and start its
SQL server. The tests assume the user `Designer` with an empty password and
these tables:

```sql
CREATE TABLE Customers (
  ID LONG,
  name STRING,
  email STRING,
  created DATE,
  credit REAL,
  active BOOLEAN,
  avatar IMAGE,
  notes TEXT
);
CREATE TABLE Orders (
  ID LONG,
  customerID LONG,
  placedAt TIME,
  total REAL,
  extra OBJECT,
  payload BLOB
);
```

Run:

```sh
cmake -S . -B build \
  -DFOURD_ENABLE_LIVE_TESTS=ON \
  -DFOURD_LIVE_TEST_TLS=required
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Override the target with environment variables:

```sh
FOURD_TEST_HOST=192.0.2.10 FOURD_TEST_PORT=19812 ctest --test-dir build -R live
FOURD_TEST_TLS=preferred ctest --test-dir build -R live
```

The integration test expects a disposable data file. It mutates rows with ID
900001 and deletes them at the end.

## TLS testing

A 4D SQL server with **Enable TLS** checked serves TLS for the entire
connection. There is no plain-text fallback on the same port. Run either the
plain live test or the TLS live test, not both against the same server
configuration:

```sh
# TLS-only server
cmake -S . -B build -DFOURD_ENABLE_LIVE_TESTS=ON -DFOURD_LIVE_TEST_TLS=required
```

For manual verification with an untrusted self-signed server certificate,
use `FOURD_TLS_REQUIRED`. Verification modes are tested with a CA-signed
certificate that the test runner trusts.

## GitHub Actions

The CI workflow builds and runs the unit tests on macOS, Windows and Linux.
Live tests are opt-in and require a 4D server; they are not part of the
hosted CI matrix.
