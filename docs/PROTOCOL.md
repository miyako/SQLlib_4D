---
title: Wire protocol
permalink: /protocol/
---

# 4D SQL wire protocol notes

This document records the protocol details implemented by `lib4d_sql`. It is
based on observed 4D SQL server traffic (verified with 4D 21 R5). The
protocol is text-framed and is not documented as a public standard.

## Frame format

Requests and responses have the same outer framing:

```
<n> <command>\r\n
Header-Name: value\r\n
Header-Name: value\r\n
\r\n
<binary payload, length determined by headers>
```

The sequence number is incremented for each request. The server echoes it in
its response. A request with no payload ends after the empty line.

## Commands used

| Command | Purpose |
| --- | --- |
| `LOGIN` | Authenticate using base64 credentials. |
| `EXECUTE-STATEMENT` | Prepare/execute SQL and request the first result page. |
| `FETCH-RESULT` | Retrieve a later page of rows. |
| `CLOSE-STATEMENT` | Release a server-side statement/result. |
| `LOGOUT` | End the session. |

## LOGIN

Headers include:

```
USER-NAME-BASE64: <base64 UTF-8 user name>
USER-PASSWORD-BASE64: <base64 UTF-8 password>
PREFERRED-IMAGE-TYPES:
REPLY-WITH-BASE64-TEXT: Y
PROTOCOL-VERSION: 13.0
```

Credentials are encoded with standard Base64. The protocol version can be
overridden through `FOURD_OPTIONS.protocol_version`.

`PREFERRED-IMAGE-TYPES` is a space-separated list such as `png jpg`. 4D returns
`NULL` for a picture that is stored in none of them. With an empty list, which is
what the library sends, pictures come in the format they are stored in.

## EXECUTE-STATEMENT

Relevant headers:

```
STATEMENT-BASE64: <base64 SQL text>
Output-Mode: release
FIRST-PAGE-SIZE: <rows>
PARAMETER-TYPES: VK_LONG8 VK_STRING ...
PARAMETER-TYPES-SIZE: <bytes>
```

When parameters are present, the encoded values follow the blank line. The
`PARAMETER-TYPES` tokens describe each value in order. The library sends
`VK_TIME` for a C caller's `VK_TIMESTAMP` parameter because 4D rejects the
latter token for parameter binding with error `3006`.

## Response headers

The server reports metadata before the binary rows:

```
Statement-ID: 42
Command-Count: 1
Result-Type: result_set
Column-Count: 2
Row-Count: 100
Row-Count-Sent: 3
Column-Types: VK_LONG8 VK_STRING
Column-Aliases-Base64: <base64 names>
Column-Updateability: 1 0
```

For an UPDATE/INSERT/DELETE confirmation the shape is typically:

```
Column-Count: 1
Column-Types: VK_LONG8
Row-Count-Sent: 1
```

and the payload is one bare little-endian 64-bit affected row count.

`Statement-ID` is required to close a result or fetch another page.
`Column-Aliases-Base64` contains one base64 value per column, in order.

## Row payload

Binary rows have no per-row length prefix. When a result is updateable, each
row begins with a status byte or record identifier before the cells. For
ordinary read-only results, concatenate the encoded cells:

1. The first byte of a cell is `'1'` for a value, `'0'` for SQL `NULL`, or
   `'2'` for a cell error.
2. A non-NULL value is encoded according to its wire type.

All fixed-width integers are little-endian.

A byte `0xFF` in place of a row or cell means that the server could not go on,
for instance because a record failed to load. An `int32` error code (such as
1220) follows and ends the reply, whatever `Row-Count-Sent` promised. The next
request can be sent as usual.

### Several statements

A query may hold several statements separated by `;`. The header then describes
all of them, for instance for `INSERT ...; SELECT ID, name ...`:

```
Command-Count: 2
Result-Type: Update-Count Result-Set
Column-Count: 1 2
Row-Count: 1 3
Column-Types: VK_LONG8 VK_LONG VK_STRING
Column-Updateability: Y Y
Row-Count-Sent: 1
```

`Column-Updateability` skips the update counts. Only the rows of the last
statement follow, but `Row-Count-Sent` is derived from the first one:

- If the last statement has more rows, the others are had with `FETCH-RESULT`.
- If it has fewer, its rows are followed by `0xFF` and the code 1001.
- If it is an update count, that is repeated `Row-Count-Sent` times, which may
  be zero. The count is unknown in that case.

### Cell encodings

| Type | Payload after the status byte |
| --- | --- |
| `VK_BOOLEAN` | `int16` |
| `VK_BYTE` | `int16` |
| `VK_WORD` | `int16` |
| `VK_LONG` | `int32` |
| `VK_LONG8` | `int64` |
| `VK_DURATION` | `int64` milliseconds |
| `VK_REAL` | IEEE-754 `double` |
| `VK_FLOAT` | `int32 exp`, `char sign`, `int32 length`, mantissa bytes |
| `VK_TIME` | `uint16 year`, `uint8 month`, `uint8 day`, `uint32 milliseconds` |
| `VK_TIMESTAMP` | same layout as `VK_TIME` in result rows |
| `VK_STRING`, `VK_TEXT` | `int32 length`, then bytes |
| `VK_BLOB`, `VK_IMAGE`, `VK_BLOB_OBJ` | `int32 length`, then bytes |

For strings, a negative `INT32` length means the following value is UTF-16LE
measured in code units; the absolute value is the number of code units. A
non-negative length means UTF-8 bytes. The library converts non-negative
UTF-8 values to the uniform UTF-16LE representation used by
`FOURD_STRING`.

`VK_BLOB_OBJ` contains 4D's internal object encoding. It is deliberately
opaque. Use SQL to serialise an object field, for example:

```sql
SELECT CAST(extra AS VARCHAR) AS extra_json FROM Orders
```

## Pages and closing

`FIRST-PAGE-SIZE` controls the first response. If `Row-Count-Sent` is smaller
than `Row-Count`, the client sends `FETCH-RESULT` for the next page. A
statement is closed with `CLOSE-STATEMENT`; the connection itself is ended
with `LOGOUT`.

## TLS

With TLS enabled in 4D, the TLS handshake starts immediately on the TCP
connection. There is no STARTTLS command. The library performs the handshake
before sending the `LOGIN` frame. See [TLS setup](tls/) for configuration.

## Compatibility notes

- The protocol is sensitive to exact header values and non-standard chunks.
- There is no version negotiation beyond the `PROTOCOL-VERSION` header.
- 4D SQL parameters must use the correct type token; mismatched types can
  produce server-side parser errors rather than clean client errors.
- Unknown parameters or types should be probed against a disposable database.
