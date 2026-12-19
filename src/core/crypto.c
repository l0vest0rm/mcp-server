#include "core/crypto.h"

#include <CommonCrypto/CommonDigest.h>
#include <CommonCrypto/CommonHMAC.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char HEX_LOWER[] = "0123456789abcdef";
static const char B64URL[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

void crypto_sha256_raw(const void *data, size_t len, uint8_t out[32]) {
    CC_SHA256(data, (CC_LONG)len, out);
}

void crypto_sha256_hex(const void *data, size_t len, char out_hex[65]) {
    uint8_t digest[32];
    crypto_sha256_raw(data, len, digest);
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2] = HEX_LOWER[digest[i] >> 4];
        out_hex[i * 2 + 1] = HEX_LOWER[digest[i] & 0x0f];
    }
    out_hex[64] = '\0';
}

void crypto_hmac_sha256_raw(const void *key, size_t key_len,
                            const void *data, size_t data_len,
                            uint8_t out[32]) {
    CCHmac(kCCHmacAlgSHA256, key, key_len, data, data_len, out);
}

size_t crypto_base64url_encode(const uint8_t *in, size_t in_len, char *out, size_t out_cap) {
    size_t needed = ((in_len * 4) + 2) / 3;
    if (out_cap < needed + 1) {
        return 0;
    }
    size_t i = 0, j = 0;
    while (i + 3 <= in_len) {
        uint32_t v = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8) | in[i + 2];
        out[j++] = B64URL[(v >> 18) & 0x3f];
        out[j++] = B64URL[(v >> 12) & 0x3f];
        out[j++] = B64URL[(v >> 6) & 0x3f];
        out[j++] = B64URL[v & 0x3f];
        i += 3;
    }
    size_t rem = in_len - i;
    if (rem == 1) {
        uint32_t v = (uint32_t)in[i] << 16;
        out[j++] = B64URL[(v >> 18) & 0x3f];
        out[j++] = B64URL[(v >> 12) & 0x3f];
    } else if (rem == 2) {
        uint32_t v = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8);
        out[j++] = B64URL[(v >> 18) & 0x3f];
        out[j++] = B64URL[(v >> 12) & 0x3f];
        out[j++] = B64URL[(v >> 6) & 0x3f];
    }
    out[j] = '\0';
    return j;
}

static int b64_val(unsigned char c, bool url_safe) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
    if (c >= '0' && c <= '9') return 52 + (c - '0');
    if (url_safe) {
        if (c == '-') return 62;
        if (c == '_') return 63;
    } else {
        if (c == '+') return 62;
        if (c == '/') return 63;
    }
    return -1;
}

static bool b64_decode_impl(const char *in, size_t in_len, bool url_safe,
                            uint8_t *out, size_t out_cap, size_t *out_len) {
    while (in_len > 0 && in[in_len - 1] == '=') {
        if (url_safe) return false;
        in_len--;
    }
    if (in_len % 4 == 1) {
        return false;
    }
    size_t expected = (in_len / 4) * 3 + (in_len % 4 == 2 ? 1 : (in_len % 4 == 3 ? 2 : 0));
    if (out_cap < expected) {
        return false;
    }
    size_t i = 0, j = 0;
    while (i + 4 <= in_len) {
        int a = b64_val((unsigned char)in[i], url_safe);
        int b = b64_val((unsigned char)in[i + 1], url_safe);
        int c = b64_val((unsigned char)in[i + 2], url_safe);
        int d = b64_val((unsigned char)in[i + 3], url_safe);
        if (a < 0 || b < 0 || c < 0 || d < 0) return false;
        uint32_t v = ((uint32_t)a << 18) | ((uint32_t)b << 12) | ((uint32_t)c << 6) | (uint32_t)d;
        out[j++] = (uint8_t)((v >> 16) & 0xff);
        out[j++] = (uint8_t)((v >> 8) & 0xff);
        out[j++] = (uint8_t)(v & 0xff);
        i += 4;
    }
    size_t rem = in_len - i;
    if (rem == 2) {
        int a = b64_val((unsigned char)in[i], url_safe);
        int b = b64_val((unsigned char)in[i + 1], url_safe);
        if (a < 0 || b < 0) return false;
        uint32_t v = ((uint32_t)a << 18) | ((uint32_t)b << 12);
        out[j++] = (uint8_t)((v >> 16) & 0xff);
    } else if (rem == 3) {
        int a = b64_val((unsigned char)in[i], url_safe);
        int b = b64_val((unsigned char)in[i + 1], url_safe);
        int c = b64_val((unsigned char)in[i + 2], url_safe);
        if (a < 0 || b < 0 || c < 0) return false;
        uint32_t v = ((uint32_t)a << 18) | ((uint32_t)b << 12) | ((uint32_t)c << 6);
        out[j++] = (uint8_t)((v >> 16) & 0xff);
        out[j++] = (uint8_t)((v >> 8) & 0xff);
    }
    if (out_len) *out_len = j;
    return true;
}

bool crypto_base64url_decode(const char *in, size_t in_len, uint8_t *out, size_t out_cap, size_t *out_len) {
    return b64_decode_impl(in, in_len, true, out, out_cap, out_len);
}

bool crypto_base64_decode(const char *in, size_t in_len, uint8_t *out, size_t out_cap, size_t *out_len) {
    return b64_decode_impl(in, in_len, false, out, out_cap, out_len);
}

bool crypto_hmac_sha256_b64url(const char *secret, const char *payload, char out[48]) {
    uint8_t mac[32];
    crypto_hmac_sha256_raw(secret, strlen(secret), payload, strlen(payload), mac);
    return crypto_base64url_encode(mac, 32, out, 48) == 43;
}

bool crypto_const_eq(const char *a, const char *b) {
    if (!a || !b) return false;
    size_t la = strlen(a);
    size_t lb = strlen(b);
    if (la != lb) return false;
    return timingsafe_bcmp(a, b, la) == 0;
}

void crypto_uuid_v4(char out[37]) {
    uint8_t b[16];
    arc4random_buf(b, sizeof(b));
    b[6] = (uint8_t)((b[6] & 0x0f) | 0x40);
    b[8] = (uint8_t)((b[8] & 0x3f) | 0x80);
    snprintf(out, 37,
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
             b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

void crypto_random_hex(size_t nbytes, char *out_hex) {
    uint8_t buf[64];
    size_t off = 0;
    while (off < nbytes) {
        size_t chunk = nbytes - off;
        if (chunk > sizeof(buf)) chunk = sizeof(buf);
        arc4random_buf(buf, chunk);
        for (size_t i = 0; i < chunk; i++) {
            out_hex[(off + i) * 2] = HEX_LOWER[buf[i] >> 4];
            out_hex[(off + i) * 2 + 1] = HEX_LOWER[buf[i] & 0x0f];
        }
        off += chunk;
    }
    out_hex[nbytes * 2] = '\0';
}

uint64_t now_unix_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return ts.tv_sec > 0 ? (uint64_t)ts.tv_sec : 0;
}

uint64_t now_unix_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return ts.tv_sec > 0 ? ((uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000L)) : 0;
}
