#include "state/db.h"
#include "core/log.h"

#include <stdio.h>
#include <string.h>

static const char *SCHEMA_SQL =
    "PRAGMA journal_mode=WAL;"
    "PRAGMA foreign_keys=ON;"
    "PRAGMA synchronous=NORMAL;"
    "PRAGMA busy_timeout=5000;"
    "PRAGMA journal_size_limit=16777216;"
    "CREATE TABLE IF NOT EXISTS oauth_clients("
    "  id TEXT PRIMARY KEY,"
    "  redirect_uris TEXT NOT NULL,"
    "  secret_hash TEXT,"
    "  expires_at INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS consumed_codes("
    "  hash TEXT PRIMARY KEY,"
    "  expires_at INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS mcp_sessions("
    "  id TEXT PRIMARY KEY,"
    "  client_id TEXT NOT NULL,"
    "  protocol TEXT NOT NULL,"
    "  exposure_profile TEXT NOT NULL,"
    "  touched_at INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS jobs("
    "  id TEXT PRIMARY KEY,"
    "  project_id TEXT,"
    "  command_json TEXT NOT NULL,"
    "  status TEXT NOT NULL,"
    "  exit_code INTEGER,"
    "  stdout_blob BLOB,"
    "  stderr_blob BLOB,"
    "  created_at INTEGER NOT NULL,"
    "  updated_at INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS operations("
    "  id TEXT PRIMARY KEY,"
    "  tool_name TEXT NOT NULL,"
    "  intent_digest TEXT NOT NULL,"
    "  status TEXT NOT NULL,"
    "  receipt_json TEXT,"
    "  created_at INTEGER NOT NULL,"
    "  expires_at INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS mcp_audit("
    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  method TEXT NOT NULL,"
    "  tool_name TEXT,"
    "  created_at INTEGER NOT NULL"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_oauth_clients_exp ON oauth_clients(expires_at);"
    "CREATE INDEX IF NOT EXISTS idx_consumed_codes_exp ON consumed_codes(expires_at);"
    "CREATE INDEX IF NOT EXISTS idx_mcp_sessions_touched ON mcp_sessions(touched_at);"
    "CREATE INDEX IF NOT EXISTS idx_mcp_audit_created ON mcp_audit(created_at);";

bool db_open(mcp_db_t *db, const char *path, char *errbuf, size_t errcap) {
    memset(db, 0, sizeof(*db));
    pthread_mutex_init(&db->mu, nullptr);
    int rc = sqlite3_open_v2(path, &db->conn, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        snprintf(errbuf, errcap, "sqlite3_open('%s') failed: %s", path, db->conn ? sqlite3_errmsg(db->conn) : "oom");
        if (db->conn) sqlite3_close(db->conn);
        db->conn = nullptr;
        pthread_mutex_destroy(&db->mu);
        return false;
    }
    char *errmsg = nullptr;
    rc = sqlite3_exec(db->conn, SCHEMA_SQL, nullptr, nullptr, &errmsg);
    if (rc != SQLITE_OK) {
        snprintf(errbuf, errcap, "sqlite3 schema migration failed: %s", errmsg ? errmsg : "unknown");
        sqlite3_free(errmsg);
        sqlite3_close(db->conn);
        db->conn = nullptr;
        pthread_mutex_destroy(&db->mu);
        return false;
    }
    return true;
}

void db_close(mcp_db_t *db) {
    if (!db) return;
    pthread_mutex_lock(&db->mu);
    if (db->conn) {
        sqlite3_close(db->conn);
        db->conn = nullptr;
    }
    pthread_mutex_unlock(&db->mu);
    pthread_mutex_destroy(&db->mu);
}

bool db_oauth_insert_client(mcp_db_t *db, const char *id, const char *redirect_uris_json,
                            const char *secret_hash, uint64_t expires_at) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    const char *sql = "INSERT INTO oauth_clients(id,redirect_uris,secret_hash,expires_at) VALUES(?1,?2,?3,?4)";
    bool ok = false;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, redirect_uris_json, -1, SQLITE_TRANSIENT);
        if (secret_hash) {
            sqlite3_bind_text(stmt, 3, secret_hash, -1, SQLITE_TRANSIENT);
        } else {
            sqlite3_bind_null(stmt, 3);
        }
        sqlite3_bind_int64(stmt, 4, (sqlite3_int64)expires_at);
        ok = (sqlite3_step(stmt) == SQLITE_DONE);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&db->mu);
    return ok;
}

bool db_oauth_get_client(mcp_db_t *db, const char *id,
                         char *redirect_uris_buf, size_t redirect_uris_cap,
                         char *secret_hash_buf, size_t secret_hash_cap,
                         bool *has_secret, uint64_t *expires_at) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    const char *sql = "SELECT redirect_uris, secret_hash, expires_at FROM oauth_clients WHERE id=?1";
    bool found = false;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, id, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *uris = (const char *)sqlite3_column_text(stmt, 0);
            if (redirect_uris_buf && redirect_uris_cap > 0) {
                snprintf(redirect_uris_buf, redirect_uris_cap, "%s", uris ? uris : "[]");
            }
            if (sqlite3_column_type(stmt, 1) == SQLITE_NULL) {
                if (has_secret) *has_secret = false;
                if (secret_hash_buf && secret_hash_cap > 0) secret_hash_buf[0] = '\0';
            } else {
                const char *sh = (const char *)sqlite3_column_text(stmt, 1);
                if (has_secret) *has_secret = true;
                if (secret_hash_buf && secret_hash_cap > 0) {
                    snprintf(secret_hash_buf, secret_hash_cap, "%s", sh ? sh : "");
                }
            }
            if (expires_at) {
                sqlite3_int64 exp = sqlite3_column_int64(stmt, 2);
                *expires_at = exp > 0 ? (uint64_t)exp : 0;
            }
            found = true;
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&db->mu);
    return found;
}

bool db_oauth_consume_code(mcp_db_t *db, const char *code_hash, uint64_t expires_at) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    const char *sql = "INSERT INTO consumed_codes(hash,expires_at) VALUES(?1,?2)";
    bool ok = false;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, code_hash, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)expires_at);
        ok = (sqlite3_step(stmt) == SQLITE_DONE);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&db->mu);
    return ok;
}

bool db_session_upsert(mcp_db_t *db, const char *id, const char *client_id,
                       const char *protocol, const char *exposure_profile,
                       uint64_t touched_at) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    const char *sql =
        "INSERT OR REPLACE INTO mcp_sessions(id,client_id,protocol,exposure_profile,touched_at) "
        "VALUES(?1,?2,?3,?4,?5)";
    bool ok = false;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, client_id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, protocol, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, exposure_profile, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 5, (sqlite3_int64)touched_at);
        ok = (sqlite3_step(stmt) == SQLITE_DONE);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&db->mu);
    return ok;
}

bool db_session_get(mcp_db_t *db, const char *id,
                    char *client_id_buf, size_t client_id_cap,
                    char *protocol_buf, size_t protocol_cap,
                    char *profile_buf, size_t profile_cap,
                    uint64_t *touched_at) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    const char *sql = "SELECT client_id, protocol, exposure_profile, touched_at FROM mcp_sessions WHERE id=?1";
    bool found = false;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, id, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *cid = (const char *)sqlite3_column_text(stmt, 0);
            const char *proto = (const char *)sqlite3_column_text(stmt, 1);
            const char *prof = (const char *)sqlite3_column_text(stmt, 2);
            if (client_id_buf && client_id_cap > 0) snprintf(client_id_buf, client_id_cap, "%s", cid ? cid : "");
            if (protocol_buf && protocol_cap > 0) snprintf(protocol_buf, protocol_cap, "%s", proto ? proto : "");
            if (profile_buf && profile_cap > 0) snprintf(profile_buf, profile_cap, "%s", prof ? prof : "");
            if (touched_at) {
                sqlite3_int64 t = sqlite3_column_int64(stmt, 3);
                *touched_at = t > 0 ? (uint64_t)t : 0;
            }
            found = true;
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&db->mu);
    return found;
}

bool db_session_touch(mcp_db_t *db, const char *id, uint64_t touched_at) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    const char *sql = "UPDATE mcp_sessions SET touched_at=?1 WHERE id=?2";
    bool ok = false;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, (sqlite3_int64)touched_at);
        sqlite3_bind_text(stmt, 2, id, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db->conn) > 0);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&db->mu);
    return ok;
}

bool db_session_delete(mcp_db_t *db, const char *id) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    const char *sql = "DELETE FROM mcp_sessions WHERE id=?1";
    bool ok = false;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, id, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(db->conn) > 0);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&db->mu);
    return ok;
}

void db_audit_insert(mcp_db_t *db, const char *method, const char *tool_name, uint64_t created_at) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    const char *sql = "INSERT INTO mcp_audit(method,tool_name,created_at) VALUES(?1,?2,?3)";
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, method ? method : "", -1, SQLITE_TRANSIENT);
        if (tool_name) sqlite3_bind_text(stmt, 2, tool_name, -1, SQLITE_TRANSIENT);
        else sqlite3_bind_null(stmt, 2);
        sqlite3_bind_int64(stmt, 3, (sqlite3_int64)created_at);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&db->mu);
}

void db_maintenance(mcp_db_t *db, uint64_t now, uint64_t session_ttl, uint64_t audit_ttl) {
    pthread_mutex_lock(&db->mu);
    sqlite3_stmt *stmt = nullptr;
    uint64_t sess_cutoff = now > session_ttl ? now - session_ttl : 0;
    uint64_t audit_cutoff = now > audit_ttl ? now - audit_ttl : 0;

    const char *queries[4] = {
        "DELETE FROM oauth_clients WHERE expires_at <= ?1",
        "DELETE FROM consumed_codes WHERE expires_at <= ?1",
        "DELETE FROM mcp_sessions WHERE touched_at < ?1",
        "DELETE FROM mcp_audit WHERE created_at < ?1"
    };
    uint64_t cutoffs[4] = { now, now, sess_cutoff, audit_cutoff };
    for (int i = 0; i < 4; i++) {
        if (sqlite3_prepare_v2(db->conn, queries[i], -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(stmt, 1, (sqlite3_int64)cutoffs[i]);
            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }
    pthread_mutex_unlock(&db->mu);
}

bool db_import_legacy_oauth(mcp_db_t *db, const char *legacy_db_path, int *imported_clients, char *errbuf, size_t errcap) {
    sqlite3 *src = nullptr;
    int rc = sqlite3_open_v2(legacy_db_path, &src, SQLITE_OPEN_READWRITE, nullptr);
    if (rc != SQLITE_OK) {
        snprintf(errbuf, errcap, "failed to open legacy DB '%s': %s", legacy_db_path, src ? sqlite3_errmsg(src) : "oom");
        if (src) sqlite3_close(src);
        return false;
    }

    int count = 0;
    sqlite3_stmt *sel = nullptr;
    rc = sqlite3_prepare_v2(src, "SELECT id, redirect_uris, secret_hash, expires_at FROM oauth_clients", -1, &sel, nullptr);
    if (rc != SQLITE_OK) {
        snprintf(errbuf, errcap, "legacy DB missing oauth_clients table: %s", sqlite3_errmsg(src));
        sqlite3_close(src);
        return false;
    }

    pthread_mutex_lock(&db->mu);
    sqlite3_exec(db->conn, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr);
    sqlite3_stmt *ins = nullptr;
    rc = sqlite3_prepare_v2(db->conn,
        "INSERT OR IGNORE INTO oauth_clients(id,redirect_uris,secret_hash,expires_at) VALUES(?1,?2,?3,?4)",
        -1, &ins, nullptr);
    if (rc != SQLITE_OK) {
        snprintf(errbuf, errcap, "prepare insert failed: %s", sqlite3_errmsg(db->conn));
        sqlite3_exec(db->conn, "ROLLBACK;", nullptr, nullptr, nullptr);
        pthread_mutex_unlock(&db->mu);
        sqlite3_finalize(sel);
        sqlite3_close(src);
        return false;
    }

    while (sqlite3_step(sel) == SQLITE_ROW) {
        const char *id = (const char *)sqlite3_column_text(sel, 0);
        const char *uris = (const char *)sqlite3_column_text(sel, 1);
        sqlite3_int64 exp = sqlite3_column_int64(sel, 3);
        sqlite3_reset(ins);
        sqlite3_bind_text(ins, 1, id ? id : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 2, uris ? uris : "[]", -1, SQLITE_TRANSIENT);
        if (sqlite3_column_type(sel, 2) == SQLITE_NULL) {
            sqlite3_bind_null(ins, 3);
        } else {
            const char *sh = (const char *)sqlite3_column_text(sel, 2);
            sqlite3_bind_text(ins, 3, sh ? sh : "", -1, SQLITE_TRANSIENT);
        }
        sqlite3_bind_int64(ins, 4, exp);
        if (sqlite3_step(ins) == SQLITE_DONE && sqlite3_changes(db->conn) > 0) {
            count++;
        }
    }
    sqlite3_finalize(ins);
    sqlite3_exec(db->conn, "COMMIT;", nullptr, nullptr, nullptr);
    pthread_mutex_unlock(&db->mu);

    sqlite3_finalize(sel);
    sqlite3_close(src);
    if (imported_clients) *imported_clients = count;
    log_info("db", "imported %d oauth_clients from %s", count, legacy_db_path);
    return true;
}
