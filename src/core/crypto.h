#ifndef MCP_CORE_CRYPTO_H
#define MCP_CORE_CRYPTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void crypto_sha256_raw(const void *data, size_t len, uint8_t out[32]);
void crypto_sha256_hex(const void *data, size_t len, char out_hex[65]);
void crypto_hmac_sha256_raw(const void *key, size_t key_len,
                            const void *data, size_t data_len,
                            uint8_t out[32]);

size_t crypto_base64url_encode(const uint8_t *in, size_t in_len, char *out, size_t out_cap);
bool crypto_base64url_decode(const char *in, size_t in_len, uint8_t *out, size_t out_cap, size_t *out_len);
bool crypto_base64_decode(const char *in, size_t in_len, uint8_t *out, size_t out_cap, size_t *out_len);

/* Matches Rust mcp_runtime::hmac_sha256: base64url(HMAC_SHA256(secret, payload)) */
bool crypto_hmac_sha256_b64url(const char *secret, const char *payload, char out[48]);

bool crypto_const_eq(const char *a, const char *b);
void crypto_uuid_v4(char out[37]);
void crypto_random_hex(size_t nbytes, char *out_hex);
uint64_t now_unix_sec(void);
uint64_t now_unix_ms(void);

#endif
