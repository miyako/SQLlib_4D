---
layout: default
title: lib4d_sql
---

<div class="hero">
  <span class="tag">SQLlib_4D &middot; version 2.0.2</span>
  <h1>Talk to 4D SQL from C.</h1>
  <p>A small, portable client for the 4D SQL server wire protocol. Typed values,
  prepared statements, pagination and TLS &mdash; without a heavy dependency
  stack.</p>
  <div class="hero-buttons">
    <a href="{{ site.baseurl }}/api/">API reference</a>
    <a class="secondary" href="{{ site.baseurl }}/building/">Build it</a>
    <a class="secondary" href="https://github.com/miyako/SQLlib_4D/releases">Download</a>
  </div>
</div>

## Why lib4d_sql?

<div class="feature-grid">
  <div class="feature">
    <h3>Native 4D types</h3>
    <p>Dates, times, durations, BLOBs, images and JSON-encoded object fields
    come through with their wire types intact.</p>
  </div>
  <div class="feature">
    <h3>Safe parameters</h3>
    <p>Prepared statements with typed bindings. The library handles 4D's
    historical date/time token quirks for you.</p>
  </div>
  <div class="feature">
    <h3>Paged results</h3>
    <p>Control the first page size and let the client fetch the remaining rows
    on demand.</p>
  </div>
  <div class="feature">
    <h3>TLS when you need it</h3>
    <p>Five libpq-style modes, from unencrypted development links to full
    certificate and host-name verification.</p>
  </div>
  <div class="feature">
    <h3>Everywhere</h3>
    <p>Shared and static builds for macOS universal, Windows x64, Linux x64
    and Linux arm64.</p>
  </div>
  <div class="feature">
    <h3>Tested against 4D</h3>
    <p>Unit tests plus a live integration suite exercised against a real 4D SQL
    server, including TLS.</p>
  </div>
</div>

## A query in a few lines

```c
FOURD *cnx = fourd_init();

if (fourd_connect(cnx, "127.0.0.1", "Designer", "",
                  NULL, FOURD_DEFAULT_PORT) == FOURD_OK) {
    FOURD_RESULT *rows = fourd_query(
        cnx, "SELECT ID, name FROM Customers ORDER BY ID");

    while (fourd_next_row(rows) == 1) {
        char *name = NULL;
        int length = 0;

        if (fourd_field_to_utf8(rows, 1, &name, &length)) {
            printf("%lld  %s\n",
                   (long long)*fourd_field_long(rows, 0), name);
            free(name);
        }
    }

    fourd_free_result(rows);
    fourd_free(cnx);
}
```

## Start here

- [API reference]({{ site.baseurl }}/api/) &mdash; connection, results,
  prepared statements, typed accessors and ownership rules.
- [Wire protocol]({{ site.baseurl }}/protocol/) &mdash; the framing and cell
  encodings implemented by the library.
- [Building and packaging]({{ site.baseurl }}/building/) &mdash; CMake options,
  OpenSSL and platform notes.
- [Testing]({{ site.baseurl }}/testing/) &mdash; unit and live integration
  suites.
- [TLS]({{ site.baseurl }}/tls/) &mdash; client modes and 4D server setup.
- [Migration from 1.x]({{ site.baseurl }}/migration/) &mdash; API changes and
  removed files.

<div class="note">
  <strong>Verified against 4D 21 R5.</strong> The client speaks the same
  protocol as earlier 4D versions, but new wire types such as
  <code>VK_BLOB_OBJ</code> are only understood by recent servers.
</div>

## Install

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
cmake --install build --prefix "$HOME/.local"
```

The library is available under PHP 3.0.1, Apache 2.0, LGPL 3.0, GPL 3.0 or
BSD. See the [project README](https://github.com/miyako/SQLlib_4D#license).
