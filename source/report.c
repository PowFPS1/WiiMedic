// report.c
// runs every check, saves the results to a text file on SD or USB, and keeps
// each check's conclusion for the results page. the checks still run if
// there's nowhere to save.

#include <fat.h>
#include <gccore.h>
#include <malloc.h>
#include <network.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wiiuse/wpad.h>

#include "controller_test.h"
#include "findings.h"
#include "ios_check.h"
#include "nand_health.h"
#include "network_test.h"
#include "report.h"
#include "share.h"
#include "storage_test.h"
#include "system_info.h"
#include "ui_common.h"

#define REPORT_PATH_SD  "sd:/WiiMedic_Report.txt"
#define REPORT_PATH_USB "usb:/WiiMedic_Report.txt"


static void report_write(FILE *fp, const char *fmt, ...) {
    if (!fp) return;
    va_list args;
    va_start(args, fmt);
    vfprintf(fp, fmt, args);
    va_end(args);
}


// check if a report already exists at this path. returns file size or -1.
static long check_existing(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fclose(f);
    return sz;
}


// find the next available filename like WiiMedic_Report_2.txt, _3.txt, etc.
// gives up at 99 and just overwrites that one.
static void next_available_filename(const char *dir, char *out, int outsize) {
    int n;
    for (n = 2; n <= 99; n++) {
        snprintf(out, outsize, "%s/WiiMedic_Report_%d.txt", dir, n);
        FILE *f = fopen(out, "r");
        if (!f) return;  // this name is free
        fclose(f);
    }
    snprintf(out, outsize, "%s/WiiMedic_Report_99.txt", dir);
}


// asks what to do with an existing report.
// keeping comes first so a quick A press never wipes an old report. not saving
// comes last because B picks the last one.
enum { ASK_KEEP, ASK_REPLACE, ASK_DONT_SAVE };
static int ask_what_to_do(const char *path, long size) {
    static const char *const options[] = { "Keep it and save a new one", "Replace it", "Don't save a report" };
    char detail[128];
    snprintf(detail, sizeof(detail), "%s, %.1f KB", path, (float)size / 1024.0f);
    return ui_choose("There's already a report", detail, options, 3);
}


static Finding s_findings[CHECK_COUNT];
static char    s_saved[2][64];  // what happened to the report, two short lines
static bool    s_save_failed;

const Finding *report_finding(int check) { return &s_findings[check]; }
const char    *report_saved_line(int i)  { return s_saved[i]; }
bool           report_save_failed(void)  { return s_save_failed; }

void set_finding(Finding *f, int code, FindLevel level, const char *title, const char *detail) {
    f->level = level;
    f->code  = code;
    snprintf(f->title,  sizeof(f->title),  "%s", title);
    snprintf(f->detail, sizeof(f->detail), "%s", detail);
}

static void saved(bool failed, const char *line1, const char *line2) {
    s_save_failed = failed;
    snprintf(s_saved[0], sizeof(s_saved[0]), "%s", line1);
    snprintf(s_saved[1], sizeof(s_saved[1]), "%s", line2);
}

// one check: its rows, its part of the report and its conclusion
static void do_check(FILE *fp, CheckId id, const char *message, void (*run)(void),
                     void (*get_report)(char *, int), void (*get_finding)(Finding *)) {
    static char section[8192];  // too big for the stack
    ui_spin_start(message);
    ui_start_page(id);
    run();
    get_report(section, sizeof(section));
    report_write(fp, "%s", section);
    get_finding(&s_findings[id]);
}


void run_report_generator(void) {
    // save_path as a fixed buffer so we never have a dangling pointer
    static char save_path[256];
    FILE *fp = NULL;
    bool wanted = true;

    save_path[0] = '\0';

    long existing_sd  = check_existing(REPORT_PATH_SD);
    long existing_usb = check_existing(REPORT_PATH_USB);
    long existing_sz  = -1;
    // which base dir the existing report lives on (for numbering new files)
    const char *base_dir = NULL;
    // path of the existing report (points into REPORT_PATH_SD/USB literals)
    const char *existing_path = NULL;

    if (existing_sd >= 0) {
        existing_sz   = existing_sd;
        existing_path = REPORT_PATH_SD;
        base_dir      = "sd:";
    } else if (existing_usb >= 0) {
        existing_sz   = existing_usb;
        existing_path = REPORT_PATH_USB;
        base_dir      = "usb:";
    }

    if (existing_sz >= 0) {
        int action = ask_what_to_do(existing_path, existing_sz);
        if (action == ASK_DONT_SAVE) {
            wanted = false;
        } else if (action == ASK_KEEP) {
            // keep the old one, find a new numbered name
            next_available_filename(base_dir, save_path, sizeof(save_path));
        } else {
            // overwrite
            strncpy(save_path, existing_path, sizeof(save_path) - 1);
            save_path[sizeof(save_path) - 1] = '\0';
        }
    } else {
        // no existing report - try SD first, then USB
        fp = fopen(REPORT_PATH_SD, "w");
        if (fp) {
            fclose(fp);
            strncpy(save_path, REPORT_PATH_SD, sizeof(save_path) - 1);
        } else {
            fp = fopen(REPORT_PATH_USB, "w");
            if (fp) {
                fclose(fp);
                strncpy(save_path, REPORT_PATH_USB, sizeof(save_path) - 1);
            }
        }
        save_path[sizeof(save_path) - 1] = '\0';
    }

    if (!wanted) {
        saved(false, "Report not saved", "");
    } else if (save_path[0] == '\0') {
        saved(true, "Report not saved", "No FAT32 SD card or USB drive found");
    } else {
        fp = fopen(save_path, "w");
        if (!fp) saved(true, "Report not saved", "The card may be locked or full");
    }

    report_write(fp,
        "==========================================================\n"
        "     WiiMedic Diagnostic Report v" WIIMEDIC_VERSION "\n"
        "==========================================================\n\n"
        "Generated by WiiMedic - Wii System Diagnostic & Health Monitor\n"
        "Post this file when asking for help on forums or Reddit.\n"
        "----------------------------------------------------------\n\n");

    do_check(fp, CHECK_SYSTEM,  "[1/6] Checking the system",
             run_system_info,  get_system_info_report,  get_system_finding);
    do_check(fp, CHECK_NAND,    "[2/6] Checking the Wii's memory",
             run_nand_health,  get_nand_health_report,  get_nand_finding);
    do_check(fp, CHECK_IOS,     "[3/6] Checking IOS",
             run_ios_check,    get_ios_check_report,    get_ios_finding);
    do_check(fp, CHECK_STORAGE, "[4/6] Testing SD and USB speed",
             run_storage_test, get_storage_test_report, get_storage_finding);
    do_check(fp, CHECK_PADS,    "[5/6] Looking for controllers",
             scan_controllers_quick, get_controller_test_report, get_controller_finding);

    // let IOS breathe after the NAND/IOS reads before hitting the WiFi stack
    ui_spin_start("[6/6] Checking WiFi, this can take a minute");
    int i;
    net_deinit();
    for (i = 0; i < 60; i++) VIDEO_WaitVSync();
    do_check(fp, CHECK_NET,     "[6/6] Checking WiFi, this can take a minute",
             run_network_test, get_network_test_report, get_network_finding);

    share_make();

    if (!fp) return;
    if (share_link()[0])
        report_write(fp, "These results as a page you can share:\n%s\n\n", share_link());
    report_write(fp,
        "----------------------------------------------------------\n"
        "END OF WIIMEDIC DIAGNOSTIC REPORT\n"
        "----------------------------------------------------------\n");

    bool write_failed = ferror(fp) != 0;
    if (fclose(fp) != 0) write_failed = true;

    if (write_failed)
        saved(true, "The report didn't save", "The card may be full or failing");
    else
        saved(false, strncmp(save_path, "sd:", 3) == 0 ? "Report saved to your SD card"
                                                       : "Report saved to your USB drive",
              strrchr(save_path, '/') + 1);
}
