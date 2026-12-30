#pragma once
#include "cloudbox.h"
typedef sqlite3_stmt Stmt;
// Bind format: i = Id, s = NUL-terminated UTF-8, b = blob pointer + int length.
Stmt *sql(sqlite3 *db, const char *query, const char *fmt, ...);
bool change(sqlite3 *db, const char *query, const char *fmt, ...);
Id scalar(sqlite3 *db, const char *query, const char *fmt, ...);
bool log_event(Request *r, const char *verb, const char *name);
void commit_reply(Request *r, bool ok, const char *json);
void state(Request *r);
bool auth_route(Request *r);
void digest(const void *data, int len, char out[65]);
bool token(char out[65]);
void download(Request *r, const char *link);
