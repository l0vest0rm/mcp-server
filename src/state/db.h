#ifndef MCP_STATE_DB_H
#define MCP_STATE_DB_H

#include <pthread.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    sqlite3 *conn;
    pthread_mutex_t mu;
} mcp_db_t;

bool db_open(mcp_db_t *db, const char *path, char *errbuf, size_t errcap);
void db_close(mcp_db_t *db);

/* OAuth client & consumed code operations */
bool db_oauth_insert_client(mcp_db_t *db, const char *id, const char *redirect_uris_json,
                            const char *secret_hash, uint64_t expires_at);
bool db_oauth_get_client(mcp_db_t *db, const char *id,
                         char *redirect_uris_buf, size_t redirect_uris_cap,
                         char *secret_hash_buf, size_t secret_hash_cap,
                         bool *has_secret, uint64_t *expires_at);
bool db_oauth_consume_code(mcp_db_t *db, const char *code_hash, uint64_t expires_at);

/* Legacy MCP session operations */
bool db_session_upsert(mcp_db_t *db, const char *id, const char *client_id,
                       const char *protocol, const char *exposure_profile,
                       uint64_t touched_at);
bool db_session_get(mcp_db_t *db, const char *id,
                    char *client_id_buf, size_t client_id_cap,
                    char *protocol_buf, size_t protocol_cap,
                    char *profile_buf, size_t profile_cap,
                    uint64_t *touched_at);
bool db_session_touch(mcp_db_t *db, const char *id, uint64_t touched_at);
bool db_session_delete(mcp_db_t *db, const char *id);

/* Audit & cleanup */
void db_audit_insert(mcp_db_t *db, const char *method, const char *tool_name, uint64_t created_at);
void db_maintenance(mcp_db_t *db, uint64_t now, uint64_t session_ttl, uint64_t audit_ttl);

/* One-time import of oauth_clients and consumed_codes from old mcp-runtime server.sqlite3 */
bool db_import_legacy_oauth(mcp_db_t *db, const char *legacy_db_path, int *imported_clients, char *errbuf, size_t errcap);

#endif
