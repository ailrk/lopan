#include "base_hash.h"

global u32 const sha256_k[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2,
};

#define Rotr32(x,n) (((x) >> (n)) | ((x) << (32 - (n))))

internal void sha256_block_portable(u32 *s, u8 const *p) {
    u32 w[64];
    for (u32 i = 0; i < 16; i++) {
        w[i] = (u32)p[4*i] << 24 | (u32)p[4*i+1] << 16 | (u32)p[4*i+2] << 8 | (u32)p[4*i+3];
    }
    for (u32 i = 16; i < 64; i++) {
        u32 s0 = Rotr32(w[i-15], 7) ^ Rotr32(w[i-15], 18) ^ (w[i-15] >> 3);
        u32 s1 = Rotr32(w[i-2], 17) ^ Rotr32(w[i-2], 19)  ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    u32 a = s[0], b = s[1], c = s[2], d = s[3], e = s[4], f = s[5], g = s[6], h = s[7];
    for (u32 i = 0; i < 64; i++) {
        u32 S1 = Rotr32(e, 6) ^ Rotr32(e, 11) ^ Rotr32(e, 25);
        u32 ch = (e & f) ^ (~e & g);
        u32 t1 = h + S1 + ch + sha256_k[i] + w[i];
        u32 S0 = Rotr32(a, 2) ^ Rotr32(a, 13) ^ Rotr32(a, 22);
        u32 mj = (a & b) ^ (a & c) ^ (b & c);
        u32 t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s[0] += a; s[1] += b; s[2] += c; s[3] += d; s[4] += e; s[5] += f; s[6] += g; s[7] += h;
}

internal void sha256_blocks_portable(u32 *s, u8 const *p, usize n) {
    for (usize i = 0; i < n; i++) sha256_block_portable(s, p + 64*i);
}

void HashBegin(HashCtx *ctx) {
    static u32 const iv[8] = {
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19,
    };
    MemCopy(ctx->state, iv, sizeof(iv));
    ctx->total   = 0;
    ctx->buf_len = 0;
}

void HashUpdate(HashCtx *ctx, String8 data) {
    u8 const *p = data.str;
    usize     n = data.size;
    if (!n) return;                               /* (an empty string may have no pointer) */
    ctx->total += n;
    if (ctx->buf_len) {
        usize take = Min(n, 64 - ctx->buf_len);
        MemCopy(ctx->buf + ctx->buf_len, p, take);
        ctx->buf_len += (u32)take; p += take; n -= take;
        if (ctx->buf_len < 64) return;
        sha256_blocks_portable(ctx->state, ctx->buf, 1);
        ctx->buf_len = 0;
    }
    if (n >= 64) {
        usize blocks = n / 64;
        sha256_blocks_portable(ctx->state, p, blocks);
        p += blocks * 64; n -= blocks * 64;
    }
    if (n) { MemCopy(ctx->buf, p, n); ctx->buf_len = (u32)n; }
}

Hash HashEnd(HashCtx *ctx) {
    u64 bits = ctx->total * 8;
    u8  pad[72] = { 0x80 };
    usize pad_len = (ctx->buf_len < 56) ? (56 - ctx->buf_len) : (120 - ctx->buf_len);
    for (u32 i = 0; i < 8; i++) pad[pad_len + i] = (u8)(bits >> (56 - 8*i));
    u64 total = ctx->total;
    HashUpdate(ctx, Str8(pad, pad_len + 8));
    ctx->total = total;
    Hash h;
    for (u32 i = 0; i < 8; i++) {
        h.b[4*i]   = (u8)(ctx->state[i] >> 24);
        h.b[4*i+1] = (u8)(ctx->state[i] >> 16);
        h.b[4*i+2] = (u8)(ctx->state[i] >> 8);
        h.b[4*i+3] = (u8)(ctx->state[i]);
    }
    return h;
}

Hash HashBytes(String8 data) {
    HashCtx ctx;
    HashBegin(&ctx);
    HashUpdate(&ctx, data);
    return HashEnd(&ctx);
}

String8 HashToHex(Arena *arena, Hash h) {
    static u8 const digits[] = "0123456789abcdef";
    u8 *buf = (u8*)ArenaPushAligned(arena, HASH_HEX_LEN + 1, 1);
    for (u32 i = 0; i < HASH_HEX_LEN / 2; i++) {
        buf[2*i]   = digits[h.b[i] >> 4];
        buf[2*i+1] = digits[h.b[i] & 15];
    }
    buf[HASH_HEX_LEN] = 0;
    return Str8(buf, HASH_HEX_LEN);
}
