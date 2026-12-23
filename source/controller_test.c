// controller_test.c
// checks which controllers are connected and what state they're in, for the
// report. the live test screen is in pads.c.

#include <gccore.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wiiuse/wpad.h>

#include "controller_test.h"
#include "findings.h"
#include "share.h"
#include "ui_common.h"

static int s_gc_detected  = 0;
static int s_wm_detected  = 0;
static int s_drifting     = 0;  // how many sticks were off center
static int s_low_battery  = 0;  // number of the first Wii Remote that's low, 0 = none

// how far from center a stick can rest before we call it drift
#define GC_DRIFT       8.0f
#define NUNCHUK_DRIFT 15.0f

// one line per controller for the report, filled in by scan_controllers_quick
static char s_details[768];


// maps raw battery level byte to bars (0-4).
// the thresholds come from actual measured values on real hardware.
// 0x55 and above = full, it drops from there. 0x03 is basically dead.
unsigned battery_raw_to_bars(u8 raw) {
    if (raw >= 0x55) return 4;
    if (raw >= 0x44) return 3;
    if (raw >= 0x33) return 2;
    if (raw >= 0x03) return 1;
    return 0; // lol
}


static const char *extension_name(u32 type) {
    switch (type) {
        case WPAD_EXP_NONE:        return "No Extension";
        case WPAD_EXP_NUNCHUK:     return "Nunchuk";
        case WPAD_EXP_CLASSIC:     return "Classic Controller";
        case WPAD_EXP_GUITARHERO3: return "Guitar Hero Controller";
        case WPAD_EXP_WIIBOARD:    return "Balance Board";
        default:                   return "Unknown Extension";
    }
}


static float stick_dist(int x, int y) {
    return sqrtf((float)(x * x + y * y));
}


// returns a bitmask of connected GC ports. a port can come back empty if it's
// read twice in the same frame, so look over a few frames instead of once.
static u32 scan_gc_ports(void) {
    u32 mask = 0;
    int i;
    for (i = 0; i < 4; i++) {
        VIDEO_WaitVSync();
        mask |= PAD_ScanPads();
    }
    return mask;
}


// quick version used by the report generator, no UI output
void scan_controllers_quick(void) {
    int i, pos = 0;

    s_details[0]  = '\0';
    s_gc_detected = 0;
    s_drifting = s_low_battery = 0;
    {
        u32 mask = scan_gc_ports();
        for (i = 0; i < 4; i++) {
            if (!(mask & (1 << i))) continue;
            s_gc_detected++;

            int sx = PAD_StickX(i),    sy = PAD_StickY(i);
            int cx = PAD_SubStickX(i), cy = PAD_SubStickY(i);
            bool drift = stick_dist(sx, sy) > GC_DRIFT || stick_dist(cx, cy) > GC_DRIFT;
            if (drift) s_drifting++;
            pos += snprintf(s_details + pos, sizeof(s_details) - pos,
                            "GC Port %d:           Stick %d,%d  C-Stick %d,%d%s\n",
                            i + 1, sx, sy, cx, cy,
                            drift ? "  (possible drift, or being held)" : "");
        }
    }

    // still need the BT warmup, no way around it
    s_wm_detected = 0;
    for (i = 0; i < 30; i++) {
        WPAD_ScanPads();
        VIDEO_WaitVSync();
    }
    for (i = 0; i < 4; i++) {
        u32 type;
        if (WPAD_Probe(i, &type) != WPAD_ERR_NONE) continue;
        s_wm_detected++;

        WPADData *wd = WPAD_Data(i);
        if (!wd) continue;
        if (battery_raw_to_bars(wd->battery_level) <= 1 && !s_low_battery) s_low_battery = i + 1;
        pos += snprintf(s_details + pos, sizeof(s_details) - pos,
                        "Wii Remote %d:        %s, battery %u/4",
                        i + 1, extension_name(type), battery_raw_to_bars(wd->battery_level));
        if (type == WPAD_EXP_NUNCHUK) {
            int nx = wd->exp.nunchuk.js.pos.x - wd->exp.nunchuk.js.center.x;
            int ny = wd->exp.nunchuk.js.pos.y - wd->exp.nunchuk.js.center.y;
            if (stick_dist(nx, ny) > NUNCHUK_DRIFT) s_drifting++;
            pos += snprintf(s_details + pos, sizeof(s_details) - pos, ", stick %d,%d%s",
                            nx, ny, stick_dist(nx, ny) > NUNCHUK_DRIFT ?
                            " (possible drift, or being held)" : "");
        }
        pos += snprintf(s_details + pos, sizeof(s_details) - pos, "\n");
    }
}


void get_controller_test_report(char *buf, int bufsize) {
    snprintf(buf, bufsize,
             "=== CONTROLLER DIAGNOSTICS ===\n"
             "GameCube Ports Active: %d / 4\n"
             "Wii Remotes Connected: %d / 4\n"
             "%s"
             "\n",
             s_gc_detected, s_wm_detected, s_details);
}


void get_controller_finding(Finding *f) {
    char title[48];
    int n = s_gc_detected + s_wm_detected;

    if (s_drifting) {
        set_finding(f, 1, FIND_WARN, "A stick may be drifting", "Open this and let go of the stick to check.");
    } else if (s_low_battery) {
        snprintf(title, sizeof(title), "Wii Remote %d has a low battery", s_low_battery);
        set_finding(f, 2, FIND_WARN, title, "Change the batteries soon.");
    } else if (n) {
        snprintf(title, sizeof(title), n == 1 ? "1 controller found" : "%d controllers found", n);
        set_finding(f, 3, FIND_OK, title, "");
    } else {
        set_finding(f, 4, FIND_NOTE, "No controllers found", "");
    }
}


void share_controllers(void) {
    share_put(s_gc_detected, 3);
    share_put(s_wm_detected, 3);
    share_put(s_low_battery, 3);
}
