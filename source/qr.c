// qr.c
// makes QR codes. only what the share screen needs: versions 1 to 6 (up to
// 41x41) with medium error correction, so about 15% of it can be unreadable
// and phones still get it.

#include <stdlib.h>
#include <string.h>

#include "qr.h"

#define MAX_DATA  108
#define MAX_TOTAL 172

// bytes in each block, for versions 1 to 6
static const struct { u8 blocks, data, ecc; } versions[] = {
    { 1, 16, 10 }, { 1, 28, 16 }, { 1, 44, 26 }, { 2, 32, 18 }, { 2, 43, 24 }, { 4, 27, 16 },
};

typedef struct { u8 bytes[MAX_DATA]; int count; } Bits;

static void add_bits(Bits *b, u32 value, int n) {
    while (n-- > 0) {
        if (value >> n & 1) b->bytes[b->count >> 3] |= 0x80 >> (b->count & 7);
        b->count++;
    }
}


// ---------------------------------------------------------------- error correction

static u8 gf_mul(u8 a, u8 b) {
    int r = 0, i;
    for (i = 7; i >= 0; i--) {
        r = (r << 1) ^ ((r >> 7) * 0x11D);
        if (b >> i & 1) r ^= a;
    }
    return r;
}

static void add_ecc(const u8 *data, int len, u8 *ecc, int n) {
    u8 gen[32] = { 0 }, root = 1;
    int i, j;

    gen[n - 1] = 1;
    for (i = 0; i < n; i++) {
        for (j = 0; j < n; j++) {
            gen[j] = gf_mul(gen[j], root);
            if (j + 1 < n) gen[j] ^= gen[j + 1];
        }
        root = gf_mul(root, 2);
    }

    memset(ecc, 0, n);
    for (i = 0; i < len; i++) {
        u8 k = data[i] ^ ecc[0];
        memmove(ecc, ecc + 1, n - 1);
        ecc[n - 1] = 0;
        for (j = 0; j < n; j++) ecc[j] ^= gf_mul(gen[j], k);
    }
}


// ---------------------------------------------------------------- drawing

static u8 fixed[QR_MAX_SIZE][QR_MAX_SIZE];  // squares that aren't data

static void put(QrCode *qr, int x, int y, bool dark) {
    if (x < 0 || y < 0 || x >= qr->size || y >= qr->size) return;
    qr->dark[y][x] = dark;
    fixed[y][x] = 1;
}

// the squares-in-squares: big ones in three corners, a small one in the fourth
static void put_target(QrCode *qr, int cx, int cy, int r) {
    int x, y;
    for (y = -r; y <= r; y++) {
        for (x = -r; x <= r; x++) {
            int d = abs(x) > abs(y) ? abs(x) : abs(y);
            put(qr, cx + x, cy + y, r == 4 ? d != 2 && d != 4 : d != 1);
        }
    }
}

// says which mask was used. there are two copies of it
static void put_format(QrCode *qr, int mask) {
    int n = qr->size, i;
    u32 rem = mask, bits;
    for (i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    bits = ((u32)mask << 10 | rem) ^ 0x5412;

    for (i = 0; i < 15; i++) {
        bool on = bits >> i & 1;
        if (i < 6)       put(qr, 8, i, on);
        else if (i < 8)  put(qr, 8, i + 1, on);
        else if (i == 8) put(qr, 7, 8, on);
        else             put(qr, 14 - i, 8, on);

        if (i < 8) put(qr, n - 1 - i, 8, on);
        else       put(qr, 8, n - 15 + i, on);
    }
    put(qr, 8, n - 8, true);
}

static bool masked(int mask, int x, int y) {
    switch (mask) {
        case 0:  return (x + y) % 2 == 0;
        case 1:  return y % 2 == 0;
        case 2:  return x % 3 == 0;
        case 3:  return (x + y) % 3 == 0;
        case 4:  return (x / 3 + y / 2) % 2 == 0;
        case 5:  return x * y % 2 + x * y % 3 == 0;
        case 6:  return (x * y % 2 + x * y % 3) % 2 == 0;
        default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

static void apply_mask(QrCode *qr, int mask) {
    int x, y;
    for (y = 0; y < qr->size; y++)
        for (x = 0; x < qr->size; x++)
            if (!fixed[y][x] && masked(mask, x, y)) qr->dark[y][x] ^= 1;
}

// how hard this would be to scan. long runs, big blocks, too much of one
// colour, and anything that looks like a corner target all count against it
static int badness(const QrCode *qr) {
    int n = qr->size, x, y, way, bad = 0, dark = 0;
    for (way = 0; way < 2; way++) {
        for (y = 0; y < n; y++) {
            int run = 0, last = -1, seen = 0;
            for (x = 0; x < n + 4; x++) {
                // the white edge around the code counts for the last one
                int d = x >= n ? 0 : way ? qr->dark[x][y] : qr->dark[y][x];
                seen = (seen << 1 | d) & 0x7FF;
                if (seen == 0x05D || seen == 0x5D0) bad += 40;
                if (x >= n) continue;
                run = d == last ? run + 1 : 1;
                last = d;
                if (run == 5)     bad += 3;
                else if (run > 5) bad++;
            }
        }
    }
    for (y = 0; y < n; y++) {
        for (x = 0; x < n; x++) {
            int d = qr->dark[y][x];
            dark += d;
            if (x + 1 < n && y + 1 < n && d == qr->dark[y][x + 1] &&
                d == qr->dark[y + 1][x] && d == qr->dark[y + 1][x + 1]) bad += 3;
        }
    }
    return bad + abs(dark * 20 - n * n * 10) / (n * n) * 10;
}


bool qr_make(QrCode *qr, const char *text, const char *code) {
    static Bits b;
    static u8 all[MAX_TOTAL];
    int text_len = strlen(text), code_len = strlen(code);
    int need = 4 + 8 + text_len * 8 + 4 + 9 + code_len / 2 * 11 + code_len % 2 * 6;
    int v = 0, i, j, n = 0;

    while (versions[v].blocks * versions[v].data * 8 < need)
        if (++v == sizeof(versions) / sizeof(versions[0])) return false;
    const int blocks = versions[v].blocks, data = versions[v].data, ecc = versions[v].ecc;
    const int room = blocks * data * 8;

    // the text as bytes, then the code packed two letters at a time
    memset(&b, 0, sizeof(b));
    add_bits(&b, 4, 4);
    add_bits(&b, text_len, 8);
    for (i = 0; i < text_len; i++) add_bits(&b, (u8)text[i], 8);
    add_bits(&b, 2, 4);
    add_bits(&b, code_len, 9);
    for (i = 0; i < code_len; i += 2) {
        int c0 = code[i], c1 = code[i + 1];
        c0 = c0 <= '9' ? c0 - '0' : c0 - 'A' + 10;
        if (!c1) { add_bits(&b, c0, 6); break; }
        c1 = c1 <= '9' ? c1 - '0' : c1 - 'A' + 10;
        add_bits(&b, c0 * 45 + c1, 11);
    }
    add_bits(&b, 0, room - b.count < 4 ? room - b.count : 4);
    add_bits(&b, 0, (8 - (b.count & 7)) & 7);
    for (i = 0; b.count < room; i++) add_bits(&b, i & 1 ? 0x11 : 0xEC, 8);

    // the blocks are shuffled together so damage in one spot is spread out
    for (i = 0; i < data; i++)
        for (j = 0; j < blocks; j++) all[n++] = b.bytes[j * data + i];
    for (j = 0; j < blocks; j++) {
        u8 e[32];
        add_ecc(b.bytes + j * data, data, e, ecc);
        for (i = 0; i < ecc; i++) all[n + i * blocks + j] = e[i];
    }
    n += blocks * ecc;

    memset(qr, 0, sizeof(*qr));
    memset(fixed, 0, sizeof(fixed));
    const int size = qr->size = 21 + v * 4;
    for (i = 8; i < size - 8; i++) {
        put(qr, i, 6, i % 2 == 0);
        put(qr, 6, i, i % 2 == 0);
    }
    put_target(qr, 3, 3, 4);
    put_target(qr, size - 4, 3, 4);
    put_target(qr, 3, size - 4, 4);
    if (v > 0) put_target(qr, size - 7, size - 7, 2);
    put_format(qr, 0);

    // data goes up and down in columns two wide, starting at the bottom right
    int bit = 0, right, step;
    for (right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (step = 0; step < size; step++) {
            int y = (right + 1) & 2 ? step : size - 1 - step;
            for (j = 0; j < 2; j++) {
                if (fixed[y][right - j]) continue;
                if (bit < n * 8) qr->dark[y][right - j] = all[bit >> 3] >> (7 - (bit & 7)) & 1;
                bit++;
            }
        }
    }

    int best = 0, least = 0;
    for (i = 0; i < 8; i++) {
        put_format(qr, i);
        apply_mask(qr, i);
        int bad = badness(qr);
        apply_mask(qr, i);  // doing it twice undoes it
        if (i == 0 || bad < least) { best = i; least = bad; }
    }
    put_format(qr, best);
    apply_mask(qr, best);
    return true;
}
