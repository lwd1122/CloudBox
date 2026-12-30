#include "db.h"
#include <stdarg.h>
static const char schema[] =
    "BEGIN;"
    "CREATE TABLE IF NOT EXISTS users(id INTEGER PRIMARY KEY,name TEXT UNIQUE COLLATE NOCASE,salt "
    "TEXT NOT NULL,pass TEXT NOT NULL);"
    "CREATE TABLE IF NOT EXISTS sessions(hash TEXT PRIMARY KEY,uid INTEGER REFERENCES "
    "users(id),expires INTEGER NOT NULL);"
    "CREATE TABLE IF NOT EXISTS nodes("
    "id INTEGER PRIMARY KEY AUTOINCREMENT,owner INTEGER NOT NULL REFERENCES users(id),parent "
    "INTEGER NOT NULL DEFAULT 0,"
    "name TEXT NOT NULL COLLATE NOCASE,folder INTEGER NOT NULL DEFAULT 0,size INTEGER NOT NULL "
    "DEFAULT 0,"
    "received INTEGER NOT NULL DEFAULT 0 CHECK(received>=0 AND received<=size),"
    "fav INTEGER DEFAULT 0,trash INTEGER DEFAULT 0,mtime INTEGER DEFAULT(unixepoch()));"
    "CREATE UNIQUE INDEX IF NOT EXISTS live_name ON nodes(owner,parent,name) WHERE trash=0;"
    "CREATE INDEX IF NOT EXISTS files_by_owner ON nodes(owner,mtime DESC);"
    "CREATE TABLE IF NOT EXISTS chunks(node INTEGER REFERENCES nodes(id) ON DELETE CASCADE,idx "
    "INTEGER NOT NULL,"
    "sha TEXT NOT NULL,body BLOB NOT NULL, PRIMARY KEY(node,idx)) WITHOUT ROWID;"
    "CREATE TABLE IF NOT EXISTS shares(link TEXT PRIMARY KEY,node INTEGER UNIQUE REFERENCES "
    "nodes(id) ON DELETE CASCADE,expires INTEGER NOT NULL);"
    "CREATE TABLE IF NOT EXISTS events(id INTEGER PRIMARY KEY,uid INTEGER REFERENCES "
    "users(id),verb TEXT,name TEXT,ts INTEGER DEFAULT(unixepoch()));"
    "CREATE INDEX IF NOT EXISTS events_by_user ON events(uid,id DESC);"
    "PRAGMA user_version=1;COMMIT;";

sqlite3 *open_database(bool setup) {
    sqlite3 *db = NULL;
    if (sqlite3_libversion_number() < 3038000 || !sqlite3_threadsafe()) {
        fprintf(stderr, "Need SQLite >= 3.38 with threads\n");
        return NULL;
    }
    if (sqlite3_open_v2(db_path, &db,
                        SQLITE_OPEN_CREATE | SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOMUTEX,
                        NULL) != SQLITE_OK)
        goto failed;
    sqlite3_busy_timeout(db, 5000);
    if (sqlite3_exec(db, "PRAGMA journal_mode=WAL;PRAGMA foreign_keys=ON;PRAGMA synchronous=FULL;",
                     NULL, NULL, NULL) != SQLITE_OK)
        goto failed;
    if (setup && (sqlite3_exec(db, "SELECT json('[]');", NULL, NULL, NULL) != SQLITE_OK ||
                  sqlite3_exec(db, schema, NULL, NULL, NULL) != SQLITE_OK))
        goto failed;
    return db;
failed:
    fprintf(stderr, "Database init: %s\n", sqlite3_errmsg(db));
    sqlite3_close(db);
    return NULL;
}
static Stmt *bind_sql(sqlite3 *db, const char *text, const char *fmt, va_list ap) {
    Stmt *st = NULL;
    if (sqlite3_prepare_v2(db, text, -1, &st, NULL) != SQLITE_OK)
        goto bad;
    if (sqlite3_bind_parameter_count(st) != (int)strlen(fmt))
        goto bad;
    for (int i = 1; *fmt; fmt++, i++) {
        int rc;
        switch (*fmt) {
        case 'i':
            rc = sqlite3_bind_int64(st, i, va_arg(ap, Id));
            break;
        case 's':
            rc = sqlite3_bind_text(st, i, va_arg(ap, const char *), -1, SQLITE_TRANSIENT);
            break;
        case 'b': {
            const void *value = va_arg(ap, const void *);
            int len = va_arg(ap, int);
            rc = sqlite3_bind_blob(st, i, value, len, SQLITE_TRANSIENT);
            break;
        }
        default:
            goto bad;
        }
        if (rc != SQLITE_OK)
            goto bad;
    }
    return st;
bad:
    fprintf(stderr, "SQL prepare: %s\n", sqlite3_errmsg(db));
    sqlite3_finalize(st);
    return NULL;
}
#define PREPARE                                                                                    \
    va_list ap;                                                                                    \
    va_start(ap, fmt);                                                                             \
    Stmt *st = bind_sql(db, query, fmt, ap);                                                       \
    va_end(ap)
Stmt *sql(sqlite3 *db, const char *query, const char *fmt, ...) {
    PREPARE;
    return st;
}
bool change(sqlite3 *db, const char *query, const char *fmt, ...) {
    PREPARE;
    bool ok = st && sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st);
    return ok;
}
Id scalar(sqlite3 *db, const char *query, const char *fmt, ...) {
    PREPARE;
    Id value = st && sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int64(st, 0) : -1;
    sqlite3_finalize(st);
    return value;
}
bool log_event(Request *r, const char *verb, const char *name) {
    return change(r->db, "INSERT INTO events(uid,verb,name) VALUES(?,?,?)", "iss", r->uid, verb,
                  name);
}
void commit_reply(Request *r, bool ok, const char *json) {
    if (ok && change(r->db, "COMMIT", "")) {
        reply(r, 200, json, NULL);
        return;
    }
    change(r->db, "ROLLBACK", "");
    error_json(r, 500, "storage");
}
// One snapshot: list metadata, not file contents or password records.
void state(Request *r) {
    Stmt *s = sql(
        r->db,
        "SELECT json_object('user',(SELECT name FROM users WHERE id=?1),'limit',?2,'chunk',?3,"
        "'nodes',json((SELECT "
        "json_group_array(json_object('id',n.id,'parent',n.parent,'name',n.name,'folder',n.folder,"
        "'size',n.size,'received',n.received,'fav',n.fav,'trash',n.trash,'mtime',n.mtime,'link',s."
        "link,'expires',s.expires))"
        " FROM nodes n LEFT JOIN shares s ON s.node=n.id AND s.expires>unixepoch() WHERE "
        "n.owner=?1)),"
        "'events',json((SELECT json_group_array(json_object('verb',verb,'name',name,'ts',ts)) FROM"
        " (SELECT * FROM events WHERE uid=?1 ORDER BY id DESC LIMIT 100))))",
        "iii", r->uid, (Id)QUOTA, (Id)CHUNK);
    char *json = NULL;
    if (s && sqlite3_step(s) == SQLITE_ROW)
        json = sqlite3_mprintf("%s", sqlite3_column_text(s, 0));
    sqlite3_finalize(s);
    reply(r, 200, json, NULL);
    sqlite3_free(json);
}
