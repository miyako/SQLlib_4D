/*
 * Socket, TLS and buffered stream I/O for lib4d_sql.
 *
 * The 4D SQL server speaks its own protocol over TCP.  When TLS is enabled
 * in the 4D server settings, TLS starts with the very first byte on the same
 * port; there is no STARTTLS negotiation.
 */
#include "fourd_int.h"

#ifdef FOURD_WITH_TLS
#  include <openssl/ssl.h>
#  include <openssl/err.h>
#  include <openssl/x509v3.h>
#endif

#include <limits.h>

#if defined(_WIN32)
#  include <windows.h>
#  define FOURD_SOCKET_ERROR_FN() WSAGetLastError()
#  define FOURD_WOULDBLOCK(e) ((e) == WSAEWOULDBLOCK || (e) == WSAEINPROGRESS)
#else
#  include <fcntl.h>
#  include <sys/select.h>
#  include <sys/time.h>
#  include <netinet/tcp.h>
#  define FOURD_SOCKET_ERROR_FN() errno
#  define FOURD_WOULDBLOCK(e) ((e) == EINPROGRESS || (e) == EWOULDBLOCK)
#endif

/* ------------------------------------------------------------------ */
/* Low-level helpers                                                  */
/* ------------------------------------------------------------------ */
static void fourd_socket_error_message(char *buffer, size_t size)
{
    int code = FOURD_SOCKET_ERROR_FN();
#if defined(_WIN32)
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   NULL, (DWORD)code, 0, buffer, (DWORD)size, NULL);
#else
    snprintf(buffer, size, "%s", strerror(code));
#endif
    if (buffer[0] == '\0')
        snprintf(buffer, size, "socket error %d", code);
}

static int fourd_socket_set_nonblocking(SOCKET fd, int nonblocking)
{
#if defined(_WIN32)
    u_long mode = nonblocking ? 1 : 0;
    return ioctlsocket(fd, FIONBIO, &mode) == 0 ? 0 : 1;
#else
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags < 0)
        return 1;
    if (nonblocking)
        flags |= O_NONBLOCK;
    else
        flags &= ~O_NONBLOCK;
    return fcntl(fd, F_SETFL, flags) == 0 ? 0 : 1;
#endif
}


static int fourd_socket_set_timeouts(SOCKET fd, unsigned int milliseconds)
{
#if defined(_WIN32)
    DWORD timeout = (DWORD)milliseconds;
    return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout,
                      sizeof(timeout)) == 0 &&
                   setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO,
                              (const char *)&timeout, sizeof(timeout)) == 0
               ? 0
               : 1;
#else
    struct timeval timeout;

    timeout.tv_sec = (time_t)(milliseconds / 1000);
    timeout.tv_usec = (suseconds_t)((milliseconds % 1000) * 1000);
    return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                      sizeof(timeout)) == 0 &&
                   setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout,
                              sizeof(timeout)) == 0
               ? 0
               : 1;
#endif
}

static int fourd_socket_wait_writable(SOCKET fd, unsigned int timeout_ms)
{
    fd_set wfds;
    struct timeval tv;

    FD_ZERO(&wfds);
    FD_SET(fd, &wfds);
    tv.tv_sec = (long)(timeout_ms / 1000);
    tv.tv_usec = (long)((timeout_ms % 1000) * 1000);
#if defined(_WIN32)
    return select(0, NULL, &wfds, NULL, &tv);
#else
    return select(fd + 1, NULL, &wfds, NULL, &tv);
#endif
}

/* ------------------------------------------------------------------ */
/* Connect / disconnect                                               */
/* ------------------------------------------------------------------ */
int fourd_socket_connect(FOURD *cnx, const char *host, unsigned int port,
                         unsigned int timeout_ms)
{
    struct addrinfo hints;
    struct addrinfo *addresses = NULL;
    struct addrinfo *address;
    char port_text[16];
    int result;
    int last_error = 0;

    if (cnx == NULL || host == NULL || host[0] == '\0')
        return FOURD_ERROR;
    if (timeout_ms == 0)
        timeout_ms = FOURD_DEFAULT_CONNECT_TIMEOUT_MS;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    snprintf(port_text, sizeof(port_text), "%u", port);

    result = getaddrinfo(host, port_text, &hints, &addresses);
    if (result != 0) {
#if defined(_WIN32)
        fourd_set_errorf(cnx, -1, "cannot resolve %s: %s", host,
                         gai_strerrorA(result));
#else
        fourd_set_errorf(cnx, -1, "cannot resolve %s: %s", host,
                         gai_strerror(result));
#endif
        return FOURD_ERROR;
    }

    for (address = addresses; address != NULL; address = address->ai_next) {
        SOCKET fd;
        int so_error = 0;
#if defined(_WIN32)
        int so_error_size = sizeof(so_error);
#else
        socklen_t so_error_size = sizeof(so_error);
#endif
        int connected = 0;

        fd = socket(address->ai_family, address->ai_socktype,
                    address->ai_protocol);
        if (fd == INVALID_SOCKET) {
            last_error = FOURD_SOCKET_ERROR_FN();
            continue;
        }

        /* A short connect timeout must never leave the socket in
         * non-blocking mode for the protocol exchange that follows. */
        if (fourd_socket_set_nonblocking(fd, 1) != 0) {
            last_error = FOURD_SOCKET_ERROR_FN();
            closesocket(fd);
            continue;
        }

        result = connect(fd, address->ai_addr, (int)address->ai_addrlen);
        if (result == SOCKET_ERROR) {
            int error = FOURD_SOCKET_ERROR_FN();

            if (!FOURD_WOULDBLOCK(error)) {
                last_error = error;
                closesocket(fd);
                continue;
            }
            result = fourd_socket_wait_writable(fd, timeout_ms);
            if (result > 0) {
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&so_error,
                               &so_error_size) == 0 &&
                    so_error == 0)
                    connected = 1;
                else
                    last_error = so_error;
            } else if (result == 0) {
                last_error = 10060; /* timeout */
            } else {
                last_error = FOURD_SOCKET_ERROR_FN();
            }
        } else {
            connected = 1;
        }

        if (connected) {
            int one = 1;

            fourd_socket_set_nonblocking(fd, 0);
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&one,
                       sizeof(one));
            cnx->socket = fd;
            cnx->connected = 1;
            freeaddrinfo(addresses);
            return FOURD_OK;
        }

        closesocket(fd);
    }

    freeaddrinfo(addresses);
    fourd_set_errorf(cnx, -1, "cannot connect to %s:%u (socket error %d)", host,
                     port, last_error);
    cnx->connected = 0;
    cnx->socket = INVALID_SOCKET;
    return FOURD_ERROR;
}

void fourd_socket_disconnect(FOURD *cnx)
{
    if (cnx == NULL)
        return;
    fourd_tls_stop(cnx);
    if (cnx->socket != INVALID_SOCKET) {
        closesocket(cnx->socket);
        cnx->socket = INVALID_SOCKET;
    }
    cnx->connected = 0;
    cnx->tls_active = 0;
}

/* ------------------------------------------------------------------ */
/* TLS                                                                */
/* ------------------------------------------------------------------ */
void fourd_tls_stop(FOURD *cnx)
{
    FOURD_INTERNAL *impl;

    if (cnx == NULL)
        return;
    impl = fourd_internal(cnx);
    if (impl == NULL)
        return;
#ifdef FOURD_WITH_TLS
    if (impl->tls != NULL) {
        SSL_shutdown((SSL *)impl->tls);
        SSL_free((SSL *)impl->tls);
        impl->tls = NULL;
    }
    if (impl->tls_ctx != NULL) {
        SSL_CTX_free((SSL_CTX *)impl->tls_ctx);
        impl->tls_ctx = NULL;
    }
#endif
    cnx->tls_active = 0;
}

int fourd_tls_start(FOURD *cnx, FOURD_TLS_MODE mode)
{
    FOURD_INTERNAL *impl;

    if (cnx == NULL)
        return FOURD_ERROR;
    impl = fourd_internal(cnx);
    if (impl == NULL)
        return FOURD_ERROR;

    if (mode == FOURD_TLS_DISABLED) {
        cnx->tls_active = 0;
        return FOURD_OK;
    }

#ifndef FOURD_WITH_TLS
    if (mode == FOURD_TLS_PREFERRED) {
        cnx->tls_active = 0;
        return FOURD_OK;
    }
    fourd_set_error(cnx, -1,
                    "TLS requested but this build has no TLS support "
                    "(FOURD_WITH_TLS)");
    return FOURD_ERROR;
#else
    {
        SSL_CTX *ctx;
        SSL *ssl;
        int verify = (mode == FOURD_TLS_VERIFY_CA ||
                      mode == FOURD_TLS_VERIFY_FULL);
        unsigned int handshake_ms =
            impl->options.connect_timeout_ms != 0
                ? impl->options.connect_timeout_ms
                : FOURD_DEFAULT_CONNECT_TIMEOUT_MS;

        if (mode == FOURD_TLS_PREFERRED && handshake_ms > 3000)
            handshake_ms = 3000;

        fourd_tls_stop(cnx);
        ctx = SSL_CTX_new(TLS_client_method());
        if (ctx == NULL) {
            fourd_set_error(cnx, -1, "SSL_CTX_new failed");
            return FOURD_ERROR;
        }
        SSL_CTX_set_options(ctx, SSL_OP_NO_SSLv2 | SSL_OP_NO_SSLv3 |
                                     SSL_OP_NO_COMPRESSION);

        if (verify) {
            if (impl->options.tls_ca_file != NULL) {
                if (SSL_CTX_load_verify_locations(
                        ctx, impl->options.tls_ca_file, NULL) != 1) {
                    fourd_set_errorf(cnx, -1,
                                     "cannot load TLS CA file %s",
                                     impl->options.tls_ca_file);
                    SSL_CTX_free(ctx);
                    return FOURD_ERROR;
                }
            } else if (SSL_CTX_set_default_verify_paths(ctx) != 1) {
                fourd_set_error(cnx, -1, "cannot load system CA store");
                SSL_CTX_free(ctx);
                return FOURD_ERROR;
            }
        }

        if (impl->options.tls_cert_file != NULL) {
            if (SSL_CTX_use_certificate_chain_file(
                    ctx, impl->options.tls_cert_file) != 1 ||
                SSL_CTX_use_PrivateKey_file(ctx, impl->options.tls_key_file,
                                            SSL_FILETYPE_PEM) != 1 ||
                SSL_CTX_check_private_key(ctx) != 1) {
                fourd_set_error(cnx, -1, "cannot load client certificate/key");
                SSL_CTX_free(ctx);
                return FOURD_ERROR;
            }
        }

        SSL_CTX_set_verify(ctx,
                           verify ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, NULL);
        ssl = SSL_new(ctx);
        if (ssl == NULL) {
            fourd_set_error(cnx, -1, "SSL_new failed");
            SSL_CTX_free(ctx);
            return FOURD_ERROR;
        }
        SSL_set_fd(ssl, (int)cnx->socket);
        {
            const char *tls_name =
                impl->tls_hostname != NULL ? impl->tls_hostname : impl->host;

            if (tls_name != NULL) {
                SSL_set_tlsext_host_name(ssl, tls_name);
                if (mode == FOURD_TLS_VERIFY_FULL) {
                    X509_VERIFY_PARAM *param = SSL_get0_param(ssl);
                    X509_VERIFY_PARAM_set1_host(param, tls_name, 0);
                }
            }
        }
        fourd_socket_set_timeouts(cnx->socket, handshake_ms);
        if (SSL_connect(ssl) != 1) {
            unsigned long err = ERR_get_error();
            char text[256] = "";

            ERR_error_string_n(err, text, sizeof(text));
            fourd_set_errorf(cnx, -1, "TLS handshake failed: %s", text);
            SSL_free(ssl);
            SSL_CTX_free(ctx);
            return FOURD_ERROR;
        }
        if (verify) {
            long verify_result = SSL_get_verify_result(ssl);

            if (verify_result != X509_V_OK) {
                fourd_set_errorf(cnx, -1, "TLS certificate verification "
                                          "failed: %s",
                                 X509_verify_cert_error_string(verify_result));
                SSL_free(ssl);
                SSL_CTX_free(ctx);
                return FOURD_ERROR;
            }
        }

        /* The protocol itself is request/response and idle connections are
         * allowed to wait for as long as the user wants. */
        fourd_socket_set_timeouts(cnx->socket, 0);
        impl->tls = ssl;
        impl->tls_ctx = ctx;
        cnx->tls_active = 1;
        return FOURD_OK;
    }
#endif
}

/* ------------------------------------------------------------------ */
/* Raw stream I/O                                                     */
/* ------------------------------------------------------------------ */
static int fourd_io_raw_read(FOURD *cnx, unsigned char *data, size_t len,
                             size_t *received)
{
    FOURD_INTERNAL *impl = fourd_internal(cnx);

    (void)impl;
    *received = 0;
    if (len == 0)
        return FOURD_OK;
#ifdef FOURD_WITH_TLS
    if (cnx->tls_active && impl->tls != NULL) {
        int n;
        int amount = len > (size_t)INT_MAX ? INT_MAX : (int)len;

        n = SSL_read((SSL *)impl->tls, data, amount);
        if (n > 0) {
            *received = (size_t)n;
            return FOURD_OK;
        }
        {
            unsigned long err = ERR_get_error();
            char text[256] = "";

            ERR_error_string_n(err, text, sizeof(text));
            fourd_set_errorf(cnx, -1, "TLS read failed: %s", text);
        }
        return FOURD_ERROR;
    }
#endif
    {
        int n;
        int amount = len > (size_t)INT_MAX ? INT_MAX : (int)len;

        n = recv(cnx->socket, (char *)data, amount, 0);
        if (n > 0) {
            *received = (size_t)n;
            return FOURD_OK;
        }
        if (n == 0) {
            fourd_set_error(cnx, -1, "server closed the connection");
            return FOURD_ERROR;
        }
        {
            char text[256];

            fourd_socket_error_message(text, sizeof(text));
            fourd_set_errorf(cnx, -1, "socket read failed: %s", text);
        }
        return FOURD_ERROR;
    }
}

int fourd_io_write(FOURD *cnx, const void *data, size_t len)
{
    FOURD_INTERNAL *impl = fourd_internal(cnx);
    const unsigned char *p = (const unsigned char *)data;

    if (cnx == NULL || impl == NULL)
        return FOURD_ERROR;
    while (len > 0) {
        int amount = len > (size_t)INT_MAX ? INT_MAX : (int)len;
        int n;

#ifdef FOURD_WITH_TLS
        if (cnx->tls_active && impl->tls != NULL) {
            n = SSL_write((SSL *)impl->tls, p, amount);
            if (n <= 0) {
                unsigned long err = ERR_get_error();
                char text[256] = "";

                ERR_error_string_n(err, text, sizeof(text));
                fourd_set_errorf(cnx, -1, "TLS write failed: %s", text);
                return FOURD_ERROR;
            }
        } else
#endif
        {
            n = send(cnx->socket, (const char *)p, amount, 0);
            if (n == SOCKET_ERROR) {
                char text[256];

                fourd_socket_error_message(text, sizeof(text));
                fourd_set_errorf(cnx, -1, "socket write failed: %s", text);
                return FOURD_ERROR;
            }
        }
        p += n;
        len -= (size_t)n;
    }
    return FOURD_OK;
}

static int fourd_io_fill(FOURD *cnx)
{
    FOURD_INTERNAL *impl = fourd_internal(cnx);
    size_t received = 0;
    unsigned char *target;
    size_t room;
    int result;

    if (impl == NULL || impl->rx == NULL)
        return FOURD_ERROR;

    if (impl->rx_pos > 0 && impl->rx_pos < impl->rx_len) {
        memmove(impl->rx, impl->rx + impl->rx_pos,
                impl->rx_len - impl->rx_pos);
        impl->rx_len -= impl->rx_pos;
        impl->rx_pos = 0;
    } else if (impl->rx_pos == impl->rx_len) {
        impl->rx_pos = 0;
        impl->rx_len = 0;
    }
    target = impl->rx + impl->rx_len;
    room = FOURD_RX_BUFFER_SIZE - impl->rx_len;
    result = fourd_io_raw_read(cnx, target, room, &received);
    if (result == FOURD_OK)
        impl->rx_len += received;
    return result;
}

int fourd_io_read_exact(FOURD *cnx, void *data, size_t len)
{
    FOURD_INTERNAL *impl = fourd_internal(cnx);
    unsigned char *p = (unsigned char *)data;

    if (cnx == NULL || impl == NULL)
        return FOURD_ERROR;
    while (len > 0) {
        size_t available = impl->rx_len - impl->rx_pos;

        if (available > 0) {
            size_t take = available < len ? available : len;

            memcpy(p, impl->rx + impl->rx_pos, take);
            impl->rx_pos += take;
            p += take;
            len -= take;
            continue;
        }
        {
            size_t received = 0;

            if (fourd_io_raw_read(cnx, p, len, &received) != FOURD_OK)
                return FOURD_ERROR;
            p += received;
            len -= received;
        }
    }
    return FOURD_OK;
}

int fourd_io_read_line(FOURD *cnx, FOURD_BUF *line)
{
    FOURD_INTERNAL *impl = fourd_internal(cnx);

    if (cnx == NULL || impl == NULL || line == NULL)
        return FOURD_ERROR;
    fourd_buf_reset(line);

    for (;;) {
        size_t available = impl->rx_len - impl->rx_pos;
        size_t i;

        for (i = 0; i < available; i++) {
            if (impl->rx[impl->rx_pos + i] == '\n')
                break;
        }
        if (i < available) {
            size_t take = i;
            size_t skip = i + 1;

            if (take > 0 && impl->rx[impl->rx_pos + take - 1] == '\r')
                take--;
            if (fourd_buf_append(line, impl->rx + impl->rx_pos, take) != 0)
                return FOURD_ERROR;
            impl->rx_pos += skip;
            return FOURD_OK;
        }
        if (available > 0) {
            if (fourd_buf_append(line, impl->rx + impl->rx_pos, available) !=
                0)
                return FOURD_ERROR;
            impl->rx_pos += available;
        }
        if (line->len > 16 * 1024 * 1024) {
            fourd_set_error(cnx, -1, "response header line is too long");
            return FOURD_ERROR;
        }
        if (fourd_io_fill(cnx) != FOURD_OK)
            return FOURD_ERROR;
    }
}
