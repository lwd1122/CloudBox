#include "db.h"
#define OK "{\"ok\":true}"
static void reject(Request *r, int code, const char *msg) {
    if (!sqlite3_get_autocommit(r->db))
        change(r->db, "ROLLBACK", "");
    error_json(r, code, msg);
}
static bool valid_name(const char *s) {
    size_t n = strlen(s);
    if (!n || n > 200 || s[0] == ' ' || s[n - 1] == ' ' || s[n - 1] == '.' ||
        strpbrk(s, "\\/:*?\"<>|"))
        return false;
    // Accept UTF-8 scalar values only. Names are metadata, never filesystem paths.
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned c = *p++;
        if (c < 32 || c == 127)
            return false;
        if (c < 128)
            continue;
        int more = c >= 194 && c <= 223   ? 1
                   : c >= 224 && c <= 239 ? 2
                   : c >= 240 && c <= 244 ? 3
                                          : -1;
        if (more < 0 || (c == 224 && *p < 160) || (c == 237 && *p > 159) ||
            (c == 240 && *p < 144) || (c == 244 && *p > 143))
            return false;
        while (more--)
            if ((*p++ & 192) != 128)
                return false;
    }
    return true;
}
static bool folder_exists(Request *r, Id parent) {
    return parent == 0 ||
           scalar(r->db, "SELECT 1 FROM nodes WHERE id=? AND owner=? AND folder=1 AND trash=0",
                  "ii", parent, r->uid) == 1;
}
static void create_node(Request *r, bool folder) {
    sqlite3 *db = r->db;
    Id size = folder ? 0 : number(r, "size"), parent = number(r, "parent");
    const char *name = param(r, "name");
    if (!valid_name(name) || size < 0 || size > MAX_FILE) {
        reject(r, 400, "invalid_file");
        return;
    }
    if (!folder_exists(r, parent)) {
        reject(r, 404, "folder");
        return;
    }
    Id used = scalar(db, "SELECT coalesce(sum(size),0) FROM nodes WHERE owner=?", "i", r->uid);
    Id count = scalar(db, "SELECT count(*) FROM nodes WHERE owner=?", "i", r->uid);
    if (used < 0 || count < 0) {
        reject(r, 500, "storage");
        return;
    }
    if (used + size > QUOTA || count >= MAX_NODES) {
        reject(r, 413, "quota");
        return;
    }
    if (!change(db, "INSERT INTO nodes(owner,parent,name,folder,size) VALUES(?,?,?,?,?)", "iisii",
                r->uid, parent, name, (Id)folder, size)) {
        bool conflict = sqlite3_errcode(db) == SQLITE_CONSTRAINT;
        reject(r, conflict ? 409 : 500, conflict ? "exists" : "storage");
        return;
    }
    Id id = sqlite3_last_insert_rowid(db);
    char out[80];
    snprintf(out, sizeof out, "{\"id\":%lld}", (long long)id);
    commit_reply(r, log_event(r, folder ? "mkdir" : size ? "begin" : "upload", name), out);
}
static void chunks(Request *r) {
    sqlite3 *db = r->db;
    Id id = number(r, "id");
    Stmt *st = sql(
        db,
        "SELECT json_object('received',received,'size',size,'hashes',"
        "json((SELECT json_group_array(sha) FROM (SELECT sha FROM chunks WHERE node=?1 ORDER BY idx))))"
        " FROM nodes WHERE id=?1 AND owner=?2 AND folder=0 AND trash=0",
        "ii", id, r->uid);
    char *data = NULL;
    if (st && sqlite3_step(st) == SQLITE_ROW)
        data = sqlite3_mprintf("%s", sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
    if (!data) {
        reject(r, 404, "missing");
        return;
    }
    reply(r, 200, data, NULL);
    sqlite3_free(data);
}
// This function runs inside BEGIN IMMEDIATE: offset validation and append are atomic.
static void append(Request *r) {
    sqlite3 *db = r->db;
    Id id = number(r, "id"), off = number(r, "offset");
    Stmt *st = sql(
        db, "SELECT received,size,name FROM nodes WHERE id=? AND owner=? AND folder=0 AND trash=0",
        "ii", id, r->uid);
    if (!st || sqlite3_step(st) != SQLITE_ROW) {
        sqlite3_finalize(st);
        reject(r, 404, "missing");
        return;
    }
    Id n = sqlite3_column_int64(st, 0), size = sqlite3_column_int64(st, 1);
    char name[201];
    snprintf(name, sizeof name, "%s", sqlite3_column_text(st, 2));
    sqlite3_finalize(st);
    if (off != n || n == size) {
        reject(r, 409, "offset");
        return;
    }
    if (r->length != (size - n > CHUNK ? CHUNK : size - n)) {
        reject(r, 400, "chunk_size");
        return;
    }
    char sha[65];
    digest(r->body, r->length, sha);
    if (strcmp(param(r, "sha"), sha)) {
        reject(r, 422, "checksum");
        return;
    }
    Id after = n + r->length;
    bool ok =
        change(db, "INSERT INTO chunks(node,idx,sha,body) VALUES(?,?,?,?)", "iisb", id, n / CHUNK,
               sha, (const void *)r->body, r->length) &&
        change(db, "UPDATE nodes SET received=?,mtime=unixepoch() WHERE id=?", "ii", after, id);
    if (ok && after == size)
        ok = log_event(r, "upload", name);
    char out[80];
    snprintf(out, sizeof out, "{\"received\":%lld}", (long long)after);
    commit_reply(r, ok, out);
}
static void modify(Request *r, const char *op) {
    sqlite3 *db = r->db;
    Id id = number(r, "id");
    Stmt *st =
        sql(db, "SELECT name,folder,trash,received=size,parent FROM nodes WHERE id=? AND owner=?",
            "ii", id, r->uid);
    if (!st || sqlite3_step(st) != SQLITE_ROW) {
        sqlite3_finalize(st);
        reject(r, 404, "missing");
        return;
    }
    char name[201];
    snprintf(name, sizeof name, "%s", sqlite3_column_text(st, 0));
    int folder = sqlite3_column_int(st, 1), trash = sqlite3_column_int(st, 2),
        complete = sqlite3_column_int(st, 3);
    Id parent = sqlite3_column_int64(st, 4);
    sqlite3_finalize(st);
    bool ok = false;
    if (!strcmp(op, "purge") && (trash || !complete)) {
        ok = change(db, "DELETE FROM nodes WHERE id=?", "i", id);
    } else if (!strcmp(op, "restore") && trash) {
        if (!folder_exists(r, parent))
            parent = 0;
        ok = change(db, "UPDATE nodes SET trash=0,parent=? WHERE id=?", "ii", parent, id);
    } else if (trash || !complete) {
        reject(r, 409, "unavailable");
        return;
    } else if (!strcmp(op, "trash")) {
        if (folder &&
            scalar(db, "SELECT count(*) FROM nodes WHERE parent=? AND trash=0", "i", id) != 0) {
            reject(r, 409, "not_empty");
            return;
        }
        ok = change(db, "DELETE FROM shares WHERE node=?", "i", id) &&
             change(db, "UPDATE nodes SET trash=1,fav=0 WHERE id=?", "i", id);
    } else if (!strcmp(op, "rename")) {
        const char *newname = param(r, "name");
        if (!valid_name(newname)) {
            reject(r, 400, "invalid_file");
            return;
        }
        ok = change(db, "UPDATE nodes SET name=?,mtime=unixepoch() WHERE id=?", "si", newname, id);
    } else if (!strcmp(op, "move") && !folder) {
        Id to = number(r, "parent");
        if (!folder_exists(r, to)) {
            reject(r, 404, "folder");
            return;
        }
        ok = change(db, "UPDATE nodes SET parent=? WHERE id=?", "ii", to, id);
    } else if (!strcmp(op, "favorite")) {
        ok = change(db, "UPDATE nodes SET fav=1-fav WHERE id=?", "i", id);
    } else if (!strcmp(op, "share") && !folder) {
        Id hours = number(r, "hours");
        if (hours != 1 && hours != 24 && hours != 168) {
            reject(r, 400, "expiry");
            return;
        }
        char link[65];
        if (!token(link)) {
            reject(r, 500, "storage");
            return;
        }
        ok =
            change(db, "INSERT OR REPLACE INTO shares(link,node,expires) VALUES(?,?,unixepoch()+?)",
                   "sii", link, id, hours * 3600);
    } else if (!strcmp(op, "revoke")) {
        ok = change(db, "DELETE FROM shares WHERE node=?", "i", id);
    } else {
        reject(r, 400, "action");
        return;
    }
    if (!ok && sqlite3_errcode(db) == SQLITE_CONSTRAINT) {
        reject(r, 409, "exists");
        return;
    }
    commit_reply(r, ok && log_event(r, op, name), OK);
}
void api(Request *r) {
    if (!r->post && !strncmp(r->path, "/s/", 3)) {
        download(r, r->path + 3);
        return;
    }
    if (auth_route(r))
        return;
    if (!r->post) {
        if (!strcmp(r->path, "/api/state"))
            state(r);
        else if (!strcmp(r->path, "/api/file"))
            download(r, NULL);
        else if (!strcmp(r->path, "/api/status"))
            chunks(r);
        else
            error_json(r, 404, "missing");
        return;
    }
    if (!change(r->db, "BEGIN IMMEDIATE", "")) {
        error_json(r, 503, "busy");
        return;
    }
    if (!strcmp(r->path, "/api/mkdir"))
        create_node(r, true);
    else if (!strcmp(r->path, "/api/upload"))
        create_node(r, false);
    else if (!strcmp(r->path, "/api/chunk"))
        append(r);
    else if (!strcmp(r->path, "/api/action"))
        modify(r, param(r, "op"));
    else
        reject(r, 404, "missing");
}
