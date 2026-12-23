// ios_check.c
// scans every installed IOS slot, figures out what's a stub, what's real,
// and what's a cIOS. mostly useful for diagnosing "why won't USB Loader GX work"
// type problems.

#include <gccore.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "findings.h"
#include "ios_check.h"
#include "share.h"
#include "system_info.h"
#include "ui_common.h"

#define MAX_REPORT 8192


// stubs Nintendo shipped to retire old IOS versions (see "IOS History" on
// wiibrew). has to be exact versions: they're all multiples of 256, but so are
// a few real ones like IOS17 v512, so there's no safe shortcut.
static const struct { u8 slot; u16 revision; } nintendo_stubs[] = {
    { 10,  768 }, { 11,  256 }, { 16,  512 }, { 20,  256 },
    { 30, 2816 }, { 40, 3072 }, { 50, 5120 }, { 51, 4864 },
    { 52, 5888 }, { 60, 6400 }, { 70, 6912 },
};

// revision 0 is always a stub, rev 65280 (0xFF00) is Nintendo's placeholder
// revision used when they stub out an IOS slot intentionally
static bool is_known_stub(u32 slot, u32 revision) {
    unsigned int i;
    if (revision == 0)     return true;
    if (revision == 65280) return true; // 0xFF00, classic Nintendo stub marker
    for (i = 0; i < sizeof(nintendo_stubs) / sizeof(nintendo_stubs[0]); i++) {
        if (nintendo_stubs[i].slot == slot && nintendo_stubs[i].revision == revision)
            return true;
    }
    return false;
}


static int compare_titles(const void *a, const void *b) {
    u64 x = *(const u64 *)a, y = *(const u64 *)b;
    return (x > y) - (x < y);
}


// semi-complete map of what each IOS slot is for.
// this is based on years of collective knowledge from wiibrew.org and
// various modding community docs. not guaranteed to be perfect.
static const char *get_ios_description(u32 slot) {
    switch (slot) {
        case 9:  case 12: case 13: case 14:
        case 15: case 17: case 21: case 22:
        case 28:          return "System Menu";
        case 30: case 31: return "Channels / WiiConnect24";
        case 33: case 34: case 35: case 37: case 38:
                          return "Used by many games";
        case 36:          return "Used by many games (important)";
        case 50:          return "System Menu 4.0+";
        case 51:          return "System Menu 4.1+";
        case 52:          return "System Menu / MIOS";
        case 53: case 55: case 56: case 57:
                          return "System Menu 4.2+";
        case 58:          return "System Menu 4.3";
        case 59: case 60: case 61: case 62:
                          return "Newer games";
        case 70:          return "System Menu 4.1K+";
        case 80:          return "System Menu 4.3";
        case 119:         return "Some games";
        case 222: case 223: return "cIOS slot";
        case 236:         return "cIOS installer slot";
        case 248: case 249: case 250: return "cIOS d2x / Waninkoko";
        case 251:         return "cIOS slot";
        case 254:         return "BootMii IOS";
        default:          return "";
    }
}


// module state - stored so the report generator can pull it later
// without having to re-run the scan
static char s_report[MAX_REPORT];
static int  s_total_ios  = 0;
static int  s_stub_count = 0;
static int  s_cios_count = 0;
static struct { u8 slot; u16 revision; } s_cios[6];  // one for each slot below
static bool s_scan_done  = false;


bool has_ios_check_run(void) { return s_scan_done; }


// the slots USB loaders use. 222-223 are Hermes, 248-251 are d2x/Waninkoko
static bool is_cios_slot(u32 slot) {
    return (slot >= 222 && slot <= 223) || (slot >= 248 && slot <= 251);
}


static void scan_failed(const char *msg) {
    ui_draw_err(msg);
    snprintf(s_report, sizeof(s_report),
             "=== IOS INSTALLATION SCAN ===\nScan failed: %s\n\n", msg);
}


void run_ios_check(void) {
    s_scan_done = false;
    u32 title_count = 0;
    s32 ret;
    u32 i;
    int rpos = 0;

    ui_printf("\n");

    ret = ES_GetNumTitles(&title_count);
    if (ret < 0 || title_count == 0) {
        char msg[64];
        snprintf(msg, sizeof(msg), "ES_GetNumTitles failed (error %d)", ret);
        scan_failed(msg);
        return;
    }

    u64 *title_list = (u64 *)memalign(32, title_count * sizeof(u64));
    if (!title_list) {
        scan_failed("Out of memory - can't allocate title list");
        return;
    }

    ret = ES_GetTitles(title_list, title_count);
    if (ret < 0) {
        char msg[64];
        snprintf(msg, sizeof(msg), "ES_GetTitles failed (error %d)", ret);
        scan_failed(msg);
        free(title_list);
        return;
    }

    // the Wii returns these in install order
    qsort(title_list, title_count, sizeof(u64), compare_titles);

    ui_printf(UI_BCYAN "   %-8s %-12s %-10s %s\n" UI_RESET, "IOS", "Revision", "Status", "Notes");

    s_total_ios  = 0;
    s_stub_count = 0;
    s_cios_count = 0;

    memset(s_report, 0, sizeof(s_report));
    rpos = snprintf(s_report, MAX_REPORT,
                    "=== IOS INSTALLATION SCAN ===\n"
                    "%-8s %-12s %-10s %s\n"
                    "-------- ------------ ---------- ----------------------------\n",
                    "IOS", "Revision", "Status", "Notes");

    for (i = 0; i < title_count; i++) {
        u32 upper = (u32)(title_list[i] >> 32);
        u32 lower = (u32)(title_list[i] & 0xFFFFFFFF);

        // only care about IOS titles (upper = 1, lower 3-255)
        // skip the system menu and shop channel title IDs
        if (upper != 1) continue;
        if (lower < 3 || lower > 255) continue;
        if (lower == 0x100 || lower == 0x101) continue;

        s_total_ios++;

        u32 tmd_size = 0;
        u32 revision = 0;
        bool is_stub = false;

        ret = ES_GetStoredTMDSize(title_list[i], &tmd_size);
        if (ret >= 0 && tmd_size > 0) {
            signed_blob *tbuf = (signed_blob *)memalign(32, tmd_size);
            if (tbuf) {
                ret = ES_GetStoredTMD(title_list[i], tbuf, tmd_size);
                if (ret >= 0) {
                    tmd *t = SIGNATURE_PAYLOAD(tbuf);
                    revision = t->title_version;
                    if (t->num_contents == 0 || is_known_stub(lower, revision))
                        is_stub = true;
                }
                free(tbuf);
            }
        }

        const char *status, *color;
        const char *desc = get_ios_description(lower);

        if (is_stub) {
            status = "STUB";
            color  = UI_BYELLOW;
            s_stub_count++;
        } else if (is_cios_slot(lower)) {
            status = "cIOS";
            color  = UI_BCYAN;
            s_cios[s_cios_count].slot     = lower;
            s_cios[s_cios_count].revision = revision;
            s_cios_count++;
        } else if (lower == 254 || lower == 236) {
            status = "BootMii";
            color  = UI_BGREEN;
        } else {
            status = "OK";
            color  = UI_BGREEN;
        }

        ui_printf("   %sIOS%-4u  rev %-8u %-10s" UI_WHITE " %s\n" UI_RESET,
                  color, lower, revision, status, desc);

        rpos += snprintf(s_report + rpos, MAX_REPORT - rpos,
                         "IOS%-4u  rev %-8u %-10s %s\n",
                         lower, revision, status, desc);
    }

    free(title_list);

    ui_draw_section("Summary");
    {
        char buf[64];

        snprintf(buf, sizeof(buf), "%d", s_total_ios);
        ui_draw_kv("Total IOS Found", buf);

        snprintf(buf, sizeof(buf), "%d", s_total_ios - s_stub_count);
        ui_draw_kv("Active (non-stub)", buf);

        snprintf(buf, sizeof(buf), "%d", s_stub_count);
        if (s_stub_count > 0)
            ui_draw_kv_color("Stub IOS", UI_BYELLOW, buf);
        else
            ui_draw_kv_color("Stub IOS", UI_BGREEN, buf);

        if (s_cios_count > 0) {
            snprintf(buf, sizeof(buf), "%d installed", s_cios_count);
            ui_draw_kv("Custom IOS (cIOS)", buf);
        }
    }

    rpos += snprintf(s_report + rpos, MAX_REPORT - rpos,
                     "\nTotal: %d | Active: %d | Stubs: %d | cIOS: %d\n\n",
                     s_total_ios, s_total_ios - s_stub_count,
                     s_stub_count, s_cios_count);

    ui_printf("\n");
    if (s_cios_count > 0) {
        ui_draw_ok("cIOS detected - USB loaders should work");
    } else {
        ui_draw_warn("No cIOS found - USB loaders won't work without one");
        ui_draw_info(is_wii_u() ? "Use the d2x cIOS Installer for vWii, not the normal one"
                                : "Install d2x cIOS via d2x cIOS Installer (slots 248-251)");
    }

    ui_printf("\n");
    s_scan_done = true;
}


void get_ios_check_report(char *buf, int bufsize) {
    strncpy(buf, s_report, bufsize - 1);
    buf[bufsize - 1] = '\0';
}


void get_ios_finding(Finding *f) {
    if (!s_scan_done)
        set_finding(f, 1, FIND_WARN, "Couldn't read the IOS list", "Open this to see what went wrong.");
    else if (s_cios_count == 0)
        set_finding(f, 2, FIND_WARN, "No cIOS installed",
                    is_wii_u() ? "USB loaders need one. Use the d2x installer for vWii."
                               : "USB loaders need one. Install d2x cIOS to use them.");
    else
        set_finding(f, 3, FIND_OK, "Ready for USB loaders", "");
}


void share_ios(void) {
    int i;
    share_put(s_scan_done ? s_total_ios : 0, 8);
    share_put(s_scan_done ? s_stub_count : 0, 8);
    share_put(s_scan_done ? s_cios_count : 0, 4);
    for (i = 0; s_scan_done && i < s_cios_count; i++) {
        share_put(s_cios[i].slot, 8);
        share_put(s_cios[i].revision, 16);
    }
}
