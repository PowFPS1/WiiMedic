// share.c
// packs the results into a link. names, addresses and the console's ID are
// never put in, so it's safe to post anywhere.

#include <gccore.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "report.h"
#include "share.h"
#include "ui_common.h"

#define SHARE_PAGE   "https://powfps1.github.io/WiiMedic/#"
#define SHARE_FORMAT 1
#define MAX_BYTES    64

static u8     s_data[MAX_BYTES];
static int    s_bits;
static char   s_link[sizeof(SHARE_PAGE) + MAX_BYTES * 8 / 5 + 2];
static QrCode s_qr;

const char   *share_link(void) { return s_link; }
const QrCode *share_qr(void)   { return &s_qr; }


void share_put(u32 value, int bits) {
    u32 max = (1u << bits) - 1;
    if (value > max) value = max;
    while (bits-- > 0) {
        if (s_bits < MAX_BYTES * 8 && (value >> bits & 1)) s_data[s_bits >> 3] |= 0x80 >> (s_bits & 7);
        s_bits++;
    }
}


// so the page can tell if part of the link got cut off
static u32 checksum(int bits) {
    u32 crc = 0xFFFF;
    int i;
    for (i = 0; i < bits; i++) {
        u32 bit = s_data[i >> 3] >> (7 - (i & 7)) & 1;
        crc = ((crc << 1) ^ (((crc >> 15) ^ bit) * 0x1021)) & 0xFFFF;
    }
    return crc;
}


void share_make(void) {
    static void (*const facts[CHECK_COUNT])(void) = {
        share_system, share_nand, share_ios, share_storage, share_controllers, share_network
    };
    int v[4] = { 0 }, i;
    char *out;

    memset(s_data, 0, sizeof(s_data));
    s_bits = 0;

    sscanf(WIIMEDIC_VERSION, "%d.%d.%d-beta%d", &v[0], &v[1], &v[2], &v[3]);
    share_put(SHARE_FORMAT, 4);
    for (i = 0; i < 4; i++) share_put(v[i], 5);
    share_put((u32)((time(NULL) - 946684800) / 86400), 15);  // days since 2000

    for (i = 0; i < CHECK_COUNT; i++) {
        share_put(report_finding(i)->code, 4);
        facts[i]();
    }
    share_put(checksum(s_bits), 16);

    s_link[0] = '\0';
    if (s_bits > MAX_BYTES * 8) return;

    // five bits a letter
    out = s_link + sprintf(s_link, "%s", SHARE_PAGE);
    const char *code = out;
    for (i = 0; i < s_bits; i += 5) {
        int n = 0, j;
        for (j = i; j < i + 5; j++)
            n = n << 1 | (j < s_bits ? s_data[j >> 3] >> (7 - (j & 7)) & 1 : 0);
        *out++ = n < 10 ? '0' + n : 'A' + n - 10;
    }
    *out = '\0';

    if (!qr_make(&s_qr, SHARE_PAGE, code)) s_link[0] = '\0';
}
