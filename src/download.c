#include "db.h"
#include <ctype.h>
static bool parse_range(const char *s, Id size, Id *a, Id *b) {
    if (!s)
        return true;
    if (strncmp(s, "bytes=", 6) || size == 0)
        return false;
    s += 6;
    char *end = NULL;
    errno = 0;
    if (*s == '-') {
        if (!isdigit((unsigned char)s[1]))
            return false;
        Id suffix = strtoll(s + 1, &end, 10);
        if (*end || errno || !suffix)
            return false;
        *a = suffix >= size ? 0 : size - suffix;
        return true;
    }
    if (!isdigit((unsigned char)*s))
        return false;
    *a = strtoll(s, &end, 10);
    if (errno || *a >= size || *end != '-')
        return false;
    if (end[1]) {
        if (!isdigit((unsigned char)end[1]))
            return false;
        Id last = strtoll(end + 1, &end, 10);
        if (*end || errno || last < *a)
            return false;
        *b = last >= size ? size - 1 : last;
    }
    return true;
}
// Immutable chunks. Release the read snapshot before each potentially slow send.
void download(Request *r, const char *link) {
    sqlite3 *db = r->db;
    Stmt *s = link ? sql(db,
                         "SELECT n.id,n.name,n.size,n.owner FROM nodes n JOIN shares t ON "
                         "t.node=n.id WHERE t.link=? AND t.expires>unixepoch() AND n.trash=0 AND "
                         "n.folder=0 AND n.received=n.size",
                         "s", link)
                   : sql(db,
                         "SELECT id,name,size,owner FROM nodes WHERE id=? AND owner=? AND trash=0 "
                         "AND folder=0 AND received=size",
                         "ii", number(r, "id"), r->uid);
    if (!s || sqlite3_step(s) != SQLITE_ROW) {
        sqlite3_finalize(s);
        error_json(r, 404, "missing");
        return;
    }
    Id id = sqlite3_column_int64(s, 0), size = sqlite3_column_int64(s, 2);
    const unsigned char *file = sqlite3_column_text(s, 1);
    char name[201], encoded[604] = {0}, extra[1024], range[128] = "";
    size_t j = 0;
    snprintf(name, sizeof name, "%s", file);
    for (; *file && j < 600; file++)
        j += (size_t)snprintf(encoded + j, 4, "%%%02X", *file);
    r->uid = sqlite3_column_int64(s, 3);
    sqlite3_finalize(s);
    Id a = 0, b = size - 1;
    if (!parse_range(r->range, size, &a, &b)) {
        snprintf(range, sizeof range, "Content-Range: bytes */%lld\r\n", (long long)size);
        header(r, 416, "application/octet-stream", 0, range);
        return;
    }
    if (r->range)
        snprintf(range, sizeof range, "Content-Range: bytes %lld-%lld/%lld\r\n", (long long)a,
                 (long long)b, (long long)size);
    snprintf(extra, sizeof extra,
             "Content-Disposition: attachment; filename=\"download\"; "
             "filename*=UTF-8''%s\r\nAccept-Ranges: bytes\r\n%s",
             encoded, range);
    unsigned char *buf = malloc(CHUNK);
    if (!buf) {
        error_json(r, 503, "busy");
        return;
    }
    s = sql(db, "SELECT body FROM chunks WHERE node=? AND idx=?", "ii", id, (Id)0);
    bool ok = s && header(r, r->range ? 206 : 200, "application/octet-stream", b - a + 1, extra);
    while (ok && a <= b) {
        sqlite3_bind_int64(s, 2, a / CHUNK);
        if (sqlite3_step(s) != SQLITE_ROW) {
            ok = false;
            break;
        }
        int skip = (int)(a % CHUNK), n = sqlite3_column_bytes(s, 0) - skip;
        if (n <= 0 || n > CHUNK) {
            ok = false;
            break;
        }
        if (n > b - a + 1)
            n = (int)(b - a + 1);
        memcpy(buf, (const unsigned char *)sqlite3_column_blob(s, 0) + skip, (size_t)n);
        sqlite3_reset(s);
        ok = send_all(r->fd, buf, n);
        a += n;
    }
    sqlite3_finalize(s);
    free(buf);
    if (ok && !r->range)
        log_event(r, link ? "shared_download" : "download", name);
}
