/**
 * @file test_http_client.c
 * @brief Tests of the HTTP client against a server on this machine
 *
 * The test starts a plain HTTP server and a TLS server with a self-signed
 * certificate, both on 127.0.0.1 and on free ports. Nothing leaves the machine.
 *
 * Run: make -f Makefile.test test_http
 */

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include "hl_http.h"

static int checks = 0;
static int failures = 0;

static void check(bool ok, const char *name) {
    checks++;
    if (!ok) {
        failures++;
    }
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
}

/* ---------- servers ---------- */

typedef struct {
    int listen_fd;
    int port;
    SSL_CTX *tls;               // NULL for plain HTTP
    pthread_t thread;
    pthread_mutex_t lock;
    int connections;
    int requests;
    char last[8192];            // the last request as it came in
} server_t;

typedef struct {
    int fd;
    SSL *ssl;
} conn_t;

static int conn_read(conn_t *c, char *buf, size_t size) {
    return c->ssl ? SSL_read(c->ssl, buf, (int)size) : (int)read(c->fd, buf, size);
}

static void conn_write(conn_t *c, const char *text) {
    if (c->ssl) {
        SSL_write(c->ssl, text, (int)strlen(text));
    } else if (write(c->fd, text, strlen(text)) < 0) {
        perror("write");
    }
}

/** Read the headers and the body that Content-Length announces */
static bool read_request(conn_t *c, char *buf, size_t size) {
    size_t used = 0;
    while (used + 1 < size) {
        int n = conn_read(c, buf + used, size - used - 1);
        if (n <= 0) {
            return false;
        }
        used += (size_t)n;
        buf[used] = '\0';
        
        char *end = strstr(buf, "\r\n\r\n");
        if (end) {
            const char *length = strcasestr(buf, "\r\nContent-Length:");
            size_t body = length && length < end ? strtoul(length + 17, NULL, 10) : 0;
            if (used >= (size_t)(end + 4 - buf) + body) {
                return true;
            }
        }
    }
    return false;
}

static void answer(server_t *s, conn_t *c) {
    char request[sizeof(s->last)];
    if (!read_request(c, request, sizeof(request))) {
        return;
    }
    
    pthread_mutex_lock(&s->lock);
    s->requests++;
    memcpy(s->last, request, sizeof(request));
    pthread_mutex_unlock(&s->lock);
    
    if (strstr(request, " /slow ")) {
        char byte;
        while (conn_read(c, &byte, 1) > 0) {
            // no answer until the client gives up
        }
    } else if (strstr(request, " /error ")) {
        conn_write(c, "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 5\r\n"
                      "Connection: close\r\n\r\nwrong");
    } else if (strstr(request, " /empty ")) {
        conn_write(c, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    } else if (strstr(request, " /redirect ")) {
        conn_write(c, "HTTP/1.1 307 Temporary Redirect\r\nLocation: /target\r\n"
                      "Content-Length: 0\r\nConnection: close\r\n\r\n");
    } else {
        conn_write(c, "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n"
                      "Connection: close\r\n\r\n{\"ok\":true}");
    }
}

static void *serve(void *arg) {
    server_t *s = arg;
    for (;;) {
        conn_t c = {.fd = accept(s->listen_fd, NULL, NULL), .ssl = NULL};
        if (c.fd < 0) {
            return NULL;
        }
        
        pthread_mutex_lock(&s->lock);
        bool stop = s->port == 0;
        s->connections++;
        pthread_mutex_unlock(&s->lock);
        
        if (!stop) {
            bool ready = true;
            if (s->tls) {
                c.ssl = SSL_new(s->tls);
                SSL_set_fd(c.ssl, c.fd);
                ready = SSL_accept(c.ssl) == 1;
            }
            if (ready) {
                answer(s, &c);
            }
            SSL_free(c.ssl);
        }
        close(c.fd);
        if (stop) {
            return NULL;
        }
    }
}

static int listen_local(int *port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = 0};
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof(addr);
    if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(fd, 8) != 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &len) != 0) {
        perror("listen");
        exit(2);
    }
    *port = ntohs(addr.sin_port);
    return fd;
}

static void server_start(server_t *s, SSL_CTX *tls) {
    memset(s, 0, sizeof(*s));
    s->tls = tls;
    s->listen_fd = listen_local(&s->port);
    pthread_mutex_init(&s->lock, NULL);
    if (pthread_create(&s->thread, NULL, serve, s) != 0) {
        perror("pthread_create");
        exit(2);
    }
}

static void server_stop(server_t *s) {
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons((uint16_t)s->port)};
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    
    pthread_mutex_lock(&s->lock);
    s->port = 0;
    pthread_mutex_unlock(&s->lock);
    
    // One more connection wakes up accept()
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        perror("connect");
        exit(2);
    }
    pthread_join(s->thread, NULL);
    close(fd);
    close(s->listen_fd);
    pthread_mutex_destroy(&s->lock);
}

/** A certificate for 127.0.0.1 that no authority signed, made for this run */
static SSL_CTX *self_signed_tls(void) {
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    EVP_PKEY *key = EVP_EC_gen("P-256");
    X509 *cert = X509_new();
    X509_NAME *name = X509_NAME_new();
    X509_EXTENSION *san = X509V3_EXT_conf_nid(NULL, NULL, NID_subject_alt_name, "IP:127.0.0.1");
    if (!ctx || !key || !cert || !name || !san) {
        fprintf(stderr, "OpenSSL setup failed\n");
        exit(2);
    }
    
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, (const unsigned char *)"127.0.0.1", -1, -1, 0);
    X509_set_version(cert, X509_VERSION_3);
    ASN1_INTEGER_set(X509_get_serialNumber(cert), 1);
    X509_gmtime_adj(X509_getm_notBefore(cert), -3600);
    X509_gmtime_adj(X509_getm_notAfter(cert), 3600);
    X509_set_subject_name(cert, name);
    X509_set_issuer_name(cert, name);
    X509_set_pubkey(cert, key);
    X509_add_ext(cert, san, -1);
    
    if (X509_sign(cert, key, EVP_sha256()) == 0 || SSL_CTX_use_certificate(ctx, cert) != 1 ||
        SSL_CTX_use_PrivateKey(ctx, key) != 1) {
        fprintf(stderr, "OpenSSL certificate failed\n");
        exit(2);
    }
    
    X509_EXTENSION_free(san);
    X509_NAME_free(name);
    X509_free(cert);
    EVP_PKEY_free(key);
    return ctx;
}

/* ---------- tests ---------- */

static char url_buf[128];

static const char *url(const char *scheme, int port, const char *path) {
    snprintf(url_buf, sizeof(url_buf), "%s://127.0.0.1:%d%s", scheme, port, path);
    return url_buf;
}

static const char *body_of(const char *request) {
    const char *end = strstr(request, "\r\n\r\n");
    return end ? end + 4 : "";
}

static double seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void test_requests(http_client_t *http, server_t *s) {
    http_response_t r = {0};
    
    lv3_error_t err = http_client_post(http, url("http", s->port, "/info"), "{\"type\":\"meta\"}",
                                       "Content-Type: application/json", &r);
    check(err == LV3_SUCCESS && r.status_code == 200, "POST is answered with 200");
    check(r.body && strcmp(r.body, "{\"ok\":true}") == 0 && r.body_size == 11, "the response body arrives");
    check(strncmp(s->last, "POST /info ", 11) == 0, "the method and the path are sent");
    check(strstr(s->last, "Content-Type: application/json\r\n") != NULL, "the header is sent");
    check(strcmp(body_of(s->last), "{\"type\":\"meta\"}") == 0, "the body is sent");
    http_response_free(&r);
    check(r.body == NULL && r.body_size == 0 && r.status_code == 0, "free clears the response");
    http_response_free(&r);
    http_response_free(NULL);
    
    err = http_client_post(http, url("http", s->port, "/info"), NULL, NULL, &r);
    check(err == LV3_SUCCESS && strncmp(s->last, "POST ", 5) == 0, "POST without a body is sent");
    check(body_of(s->last)[0] == '\0', "it does not repeat the previous body");
    check(strstr(s->last, "application/json") == NULL, "it does not repeat the previous header");
    http_response_free(&r);
    
    err = http_client_get(http, url("http", s->port, "/status"), &r);
    check(err == LV3_SUCCESS && strncmp(s->last, "GET /status ", 12) == 0 &&
          body_of(s->last)[0] == '\0', "GET after POST is a GET without a body");
    http_response_free(&r);
    
    err = http_client_post(http, url("http", s->port, "/error"), "{}", NULL, &r);
    check(err == LV3_SUCCESS && r.status_code == 500 && r.body && strcmp(r.body, "wrong") == 0,
          "an error status is returned with its body");
    http_response_free(&r);
    
    err = http_client_post(http, url("http", s->port, "/empty"), "{}", NULL, &r);
    check(err == LV3_SUCCESS && r.body && r.body[0] == '\0' && r.body_size == 0,
          "an empty answer gives an empty string, not NULL");
    http_response_free(&r);
    
    int before = s->requests;
    err = http_client_post(http, url("http", s->port, "/redirect"), "{}", NULL, &r);
    check(err == LV3_SUCCESS && r.status_code == 307, "a redirect is returned as its status");
    check(s->requests == before + 1, "a redirect is not followed");
    http_response_free(&r);
}

static void test_errors(http_client_t *http, server_t *s) {
    http_response_t r = {0};
    
    check(http_client_set_timeout(http, 0) == LV3_ERROR_INVALID_PARAMS &&
          http_client_set_timeout(http, -1) == LV3_ERROR_INVALID_PARAMS &&
          http_client_set_timeout(NULL, 1000) == LV3_ERROR_INVALID_PARAMS,
          "a timeout of 0 or less is rejected");
    check(http_client_set_timeout(http, 300) == LV3_SUCCESS, "a timeout is set");
    
    double start = seconds();
    lv3_error_t err = http_client_post(http, url("http", s->port, "/slow"), "{}", NULL, &r);
    double took = seconds() - start;
    check(err == LV3_ERROR_TIMEOUT, "a server that does not answer gives a timeout");
    check(took > 0.2 && took < 2.0, "the timeout comes at the set time");
    check(r.body == NULL && r.status_code == 0, "the response is empty after an error");
    http_client_set_timeout(http, HTTP_DEFAULT_TIMEOUT_MS);
    
    int port;
    close(listen_local(&port));
    err = http_client_get(http, url("http", port, "/"), &r);
    check(err == LV3_ERROR_NETWORK, "a closed port gives a network error");
    
    check(http_client_get(NULL, "http://127.0.0.1/", &r) == LV3_ERROR_INVALID_PARAMS &&
          http_client_get(http, NULL, &r) == LV3_ERROR_INVALID_PARAMS &&
          http_client_post(http, NULL, "{}", NULL, &r) == LV3_ERROR_INVALID_PARAMS &&
          http_client_post(http, "http://127.0.0.1/", "{}", NULL, NULL) == LV3_ERROR_INVALID_PARAMS,
          "missing arguments are rejected");
}

static void test_tls(http_client_t *http) {
    SSL_CTX *ctx = self_signed_tls();
    server_t s;
    server_start(&s, ctx);
    
    http_response_t r = {0};
    lv3_error_t err = http_client_post(http, url("https", s.port, "/exchange"), "{}", NULL, &r);
    check(err == LV3_ERROR_NETWORK && r.body == NULL, "a self-signed certificate is refused");
    http_response_free(&r);
    
    server_stop(&s);
    // server_stop() itself makes one connection
    check(s.connections == 2 && s.requests == 0, "the request is not sent to that server");
    SSL_CTX_free(ctx);
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);   // keep the output of a run that crashes
    signal(SIGPIPE, SIG_IGN);
    setenv("no_proxy", "*", 1);
    
    http_client_t *http = http_client_create();
    if (!http) {
        printf("FAIL http_client_create\n");
        return 1;
    }
    
    server_t server;
    server_start(&server, NULL);
    test_requests(http, &server);
    test_errors(http, &server);
    server_stop(&server);
    test_tls(http);
    
    http_client_destroy(http);
    http_client_destroy(NULL);
    
    if (failures) {
        printf("%d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("All tests passed\n");
    return 0;
}
