#include "db.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

static void hex_encode(const unsigned char *p, char *out) {
    static const char h[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[2 * i] = h[p[i] >> 4];
        out[2 * i + 1] = h[p[i] & 15];
    }
    out[64] = 0;
}
void digest(const void *data, int len, char out[65]) {
    unsigned char bytes[32];
    SHA256(data, (size_t)len, bytes);
    hex_encode(bytes, out);
}
bool token(char out[65]) {
    unsigned char bytes[32];
    if (RAND_bytes(bytes, sizeof bytes) != 1)
        return false;
    hex_encode(bytes, out);
    return true;
}
static bool derive(const char *pass, const char *salt, char out[65]) {
    unsigned char bytes[32];
    if (!PKCS5_PBKDF2_HMAC(pass, -1, (const unsigned char *)salt, 64, 600000, EVP_sha256(), 32,
                           bytes))
        return false;
    hex_encode(bytes, out);
    OPENSSL_cleanse(bytes, sizeof bytes);
    return true;
}
static bool valid_user(const char *user) {
    size_t n = strlen(user);
    return n >= 3 && n <= 32 &&
           strspn(user, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == n;
}
static void sign_in(Request *r, bool create) {
    char *u = param(r, "username"), *p = param(r, "password");
    if (!valid_user(u) || strlen(p) < 8 || strlen(p) > 128) {
        error_json(r, 400, "credentials");
        return;
    }
    char salt[65], pass[65], expected[65] = {0}, session[65], hash[65], extra[240];
    sqlite3 *db = r->db;
    Id uid = 0;
    if (!token(salt) || !token(session))
        goto fail;
    if (!create) {
        Stmt *st = sql(db, "SELECT id,salt,pass FROM users WHERE name=?", "s", u);
        if (st && sqlite3_step(st) == SQLITE_ROW && sqlite3_column_bytes(st, 1) == 64 &&
            sqlite3_column_bytes(st, 2) == 64) {
            uid = sqlite3_column_int64(st, 0);
            memcpy(salt, sqlite3_column_text(st, 1), 64);
            memcpy(expected, sqlite3_column_text(st, 2), 64);
        }
        sqlite3_finalize(st);
    }
    if (!derive(p, salt, pass))
        goto fail;
    OPENSSL_cleanse(p, strlen(p));
    if (!create && (!uid || CRYPTO_memcmp(pass, expected, 64))) {
        error_json(r, 401, "incorrect");
        return;
    }
    digest(session, 64, hash);
    if (!change(db, "BEGIN IMMEDIATE", ""))
        goto fail;
    if (create) {
        if (!change(db, "INSERT INTO users(name,salt,pass) VALUES(?,?,?)", "sss", u, salt, pass)) {
            if (sqlite3_errcode(db) == SQLITE_CONSTRAINT) {
                change(db, "ROLLBACK", "");
                error_json(r, 409, "exists");
                return;
            }
            goto fail;
        }
        uid = sqlite3_last_insert_rowid(db);
    }
    r->uid = uid;
    if (!change(db, "DELETE FROM sessions WHERE expires<=unixepoch()", "") ||
        !change(db, "INSERT INTO sessions VALUES(?,?,unixepoch()+604800)", "si", hash, uid) ||
        !log_event(r, create ? "register" : "login", u) || !change(db, "COMMIT", ""))
        goto fail;
    snprintf(extra, sizeof extra,
             "Set-Cookie: cb%d=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=604800\r\n", r->port,
             session);
    reply(r, 200, "{\"ok\":true}", extra);
    return;
fail:
    if (!sqlite3_get_autocommit(db))
        change(db, "ROLLBACK", "");
    error_json(r, 500, "storage");
}
bool auth_route(Request *r) {
    if (r->post && (!strcmp(r->path, "/api/register") || !strcmp(r->path, "/api/login"))) {
        sign_in(r, !strcmp(r->path, "/api/register"));
        return true;
    }
    char key[32], hash[65];
    snprintf(key, sizeof key, "cb%d=", r->port);
    for (char *p = r->cookie; p && *p;) {
        while (*p == ' ')
            p++;
        char *end = strchr(p, ';');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == strlen(key) + 64 && !strncmp(p, key, strlen(key))) {
            digest(p + strlen(key), 64, hash);
            r->uid = scalar(r->db, "SELECT uid FROM sessions WHERE hash=? AND expires>unixepoch()",
                            "s", hash);
            break;
        }
        p = end ? end + 1 : NULL;
    }
    if (r->uid <= 0) {
        error_json(r, 401, "unauthorized");
        return true;
    }
    if (r->post && !strcmp(r->path, "/api/logout")) {
        if (!change(r->db, "DELETE FROM sessions WHERE hash=?", "s", hash)) {
            error_json(r, 500, "storage");
            return true;
        }
        char extra[160];
        snprintf(extra, sizeof extra,
                 "Set-Cookie: cb%d=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict\r\n", r->port);
        reply(r, 200, "{}", extra);
        return true;
    }
    return false;
}
