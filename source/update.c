// update.c
// the shop keeps every app's meta.xml on a plain http address, which is all the
// Wii can open. so new versions show up here on their own once the shop has them.

#include <errno.h>
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <string.h>

#include "ui_common.h"
#include "update.h"

#define SHOP_HOST "hbb1.oscwii.org"
#define SHOP_FILE "/unzipped_apps/WiiMedic/apps/WiiMedic/meta.xml"
#define GIVE_UP   5000  // ms, for everything after finding the server

static char s_newer[24];

const char *update_version(void) { return s_newer; }


// turns a version into one number so they can be compared. 0 if it isn't one.
// betas come before the finished version with the same number.
static u32 version_number(const char *text, int v[4]) {
    memset(v, 0, sizeof(int) * 4);
    if (*text == 'v') text++;
    if (sscanf(text, "%3d.%3d.%3d-beta%3d", &v[0], &v[1], &v[2], &v[3]) < 2) return 0;
    int i;
    for (i = 0; i < 4; i++) if (v[i] < 0 || v[i] > 254) return 0;
    return (u32)v[0] << 24 | v[1] << 16 | v[2] << 8 | (v[3] ? v[3] : 255);
}

// finds the version in the shop's answer and keeps it if it's newer than this one
static void read_answer(const char *answer) {
    int v[4];
    u32 mine = version_number(WIIMEDIC_VERSION, v);

    if (strncmp(answer, "HTTP/1.", 7) != 0 || strncmp(answer + 8, " 200", 4) != 0) return;
    const char *found = strstr(answer, "<version>");
    if (!found || version_number(found + 9, v) <= mine) return;

    int n = snprintf(s_newer, sizeof(s_newer), "%d.%d.%d", v[0], v[1], v[2]);
    if (v[3]) snprintf(s_newer + n, sizeof(s_newer) - n, " beta %d", v[3]);
}


static bool out_of_time(u64 start) {
    if (ticks_to_millisecs(gettime() - start) > GIVE_UP) return true;
    VIDEO_WaitVSync();
    return false;
}

// everything here is non-blocking, so a server that never answers can't hang the check
void update_check(void) {
    static const char ask[] = "GET " SHOP_FILE " HTTP/1.0\r\nHost: " SHOP_HOST "\r\nUser-Agent: WiiMedic\r\n\r\n";
    static char answer[4096];
    struct sockaddr_in addr;
    u32 on = 1;
    int got = 0;
    s32 ret;

    s_newer[0] = '\0';

    struct hostent *host = net_gethostbyname(SHOP_HOST);
    if (!host || host->h_length != 4 || !host->h_addr_list[0]) return;

    s32 sock = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) return;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(80);
    memcpy(&addr.sin_addr, host->h_addr_list[0], 4);

    u64 start = gettime();
    if (net_ioctl(sock, FIONBIO, &on) < 0) goto done;

    while ((ret = net_connect(sock, (struct sockaddr *)&addr, sizeof(addr))) < 0 && ret != -EISCONN)
        if ((ret != -EINPROGRESS && ret != -EALREADY && ret != -EAGAIN) || out_of_time(start)) goto done;

    while ((ret = net_send(sock, ask, sizeof(ask) - 1, 0)) == -EAGAIN)
        if (out_of_time(start)) goto done;
    if (ret != (s32)sizeof(ask) - 1) goto done;

    while (got < (int)sizeof(answer) - 1) {
        ret = net_recv(sock, answer + got, sizeof(answer) - 1 - got, 0);
        if (ret > 0) got += ret;
        else if (ret != -EAGAIN || out_of_time(start)) break;
    }
    answer[got] = '\0';
    read_answer(answer);
done:
    net_close(sock);
}
