---
title: TLS
permalink: /tls/
---

# TLS configuration

`lib4d_sql` supports TLS using OpenSSL when the project is built with
`FOURD_WITH_TLS=ON` (the default). TLS is negotiated as soon as the TCP
connection is opened; 4D's SQL server does not use STARTTLS.

## Client modes

| Mode | Verification | Fallback |
| --- | --- | --- |
| `FOURD_TLS_DISABLED` | none | plain only |
| `FOURD_TLS_PREFERRED` | none | falls back to plain after a failed handshake |
| `FOURD_TLS_REQUIRED` | none | TLS only, no fallback |
| `FOURD_TLS_VERIFY_CA` | server chain | none |
| `FOURD_TLS_VERIFY_FULL` | server chain + host name | none |

`tls_ca_file` points at a PEM bundle. If it is `NULL`, the platform's default
trust store is used. `tls_cert_file` and `tls_key_file` add a client
certificate; without `tls_key_file`, the key is read from `tls_cert_file`.
`tls_hostname` overrides the host used for SNI and host-name verification, which
is useful when connecting to an IP address.

An IPv4 or IPv6 address, whether it is the host or `tls_hostname`, is verified
against the `IP` entries of the certificate's `subjectAltName`, not against its
`DNS` entries or common name.

```c
FOURD_OPTIONS options;

fourd_options_init(&options);
options.tls_mode = FOURD_TLS_VERIFY_FULL;
options.tls_ca_file = "ca.pem";
options.tls_hostname = "sql.example.com";

if (fourd_connect_ex(cnx, "192.0.2.10", user, password,
                     NULL, 19812, &options) != FOURD_OK) {
    fprintf(stderr, "%s\n", fourd_error(cnx));
}
```

## Configuring 4D

1. Open the database settings in 4D and enable **Enable TLS** in the SQL
   server settings.
2. Place `cert.pem` and `key.pem` next to the project folder (or next to the
   database as required by your 4D deployment). The certificate must include
   the host name clients use.
3. Start the SQL server. TLS is active from the first byte.

The settings XML used by 4D stores the switch inside the SQL publication
element:

```xml
<sql>
  <publication enable_ssl="true" port_number="19812"/>
</sql>
```

`cert.pem` must contain the certificate (including any intermediate chain) and
`key.pem` the matching private key. A self-signed certificate can be used for
testing with `FOURD_TLS_REQUIRED`, but production clients should use
`FOURD_TLS_VERIFY_FULL` with a trusted CA.

## Certificate verification testing

The repository's local test fixture can use a self-signed certificate for
`FOURD_TLS_REQUIRED`. To verify chain and host-name checks, use a CA-signed
certificate:

```sh
openssl req -x509 -newkey rsa:2048 -nodes \
  -keyout ca.key -out ca.pem -days 365 -subj "/CN=SQLlib test CA"
openssl req -newkey rsa:2048 -nodes \
  -keyout server.key -out server.csr -subj "/CN=localhost"
printf 'subjectAltName=DNS:localhost,IP:127.0.0.1\nextendedKeyUsage=serverAuth\n' > server.ext
openssl x509 -req -in server.csr -CA ca.pem -CAkey ca.key -CAcreateserial \
  -out cert.pem -days 365 -extfile server.ext
cp server.key key.pem
```

Then configure the client with `FOURD_TLS_VERIFY_FULL`, `tls_ca_file = "ca.pem"` and
`host = "localhost"`.

4D ships a default certificate with a CN of `www.4d.com` when it cannot load
the configured certificate files. If you inspect such a server, expect
verification to fail unless its issuer is explicitly trusted and the expected
host name matches. For deployment, install your own certificate.

## Security notes

- `FOURD_TLS_REQUIRED` encrypts traffic but does not authenticate the server.
  Use it only on trusted networks or for testing.
- `FOURD_TLS_VERIFY_FULL` is recommended for production.
- An empty user name is rejected by 4D even when the SQL server is not
  password protected.
- TLS protects the login exchange, which sends base64-encoded credentials.
