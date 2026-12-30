#pragma once
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#define strcasecmp _stricmp
typedef SOCKET Sock;
#define close_socket closesocket
#else
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Sock;
#define close_socket close
#define INVALID_SOCKET (-1)
#endif

#define CHUNK (1024 * 1024)
#define QUOTA (10LL * 1024 * CHUNK)
#define MAX_FILE (4LL * 1024 * CHUNK)
#define MAX_NODES 2000
#define THREADS 8
#define QUEUE 128
#define HEADER_MAX 16384
typedef sqlite3_int64 Id;
typedef struct {
    Sock fd;
    int port;
    char head[HEADER_MAX + 1];
    char *path, *params, *cookie, *range;
    bool post;
    unsigned char *body;
    int length;
    Id uid;
    sqlite3 *db;
} Request;
extern const char *db_path;
bool send_all(Sock fd, const void *buf, int n);
bool header(Request *r, int code, const char *mime, Id n, const char *extra);
void reply(Request *r, int code, const char *json, const char *extra);
void error_json(Request *r, int code, const char *msg);
void serve(Request *r);
char *param(Request *r, const char *key);
Id number(Request *r, const char *key);
sqlite3 *open_database(bool setup);
void api(Request *r);
