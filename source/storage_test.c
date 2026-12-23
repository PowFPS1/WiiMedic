// storage_test.c
// benchmarks SD card and USB drive read/write speeds and pokes around
// at the root directory a bit to see what's there. also tells you when a
// drive is plugged in but formatted in a way the Wii can't read.
//
// the benchmark writes a 1MB temp file and reads it back, repeated 3 times
// and averaged. it's not super scientific but it gives a reasonable ballpark
// for whether your card is fast enough for USB Loader GX and friends.

#include <dirent.h>
#include <fat.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/usbstorage.h>
#include <sdcard/wiisd_io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>

#include "findings.h"
#include "share.h"
#include "storage_test.h"
#include "system_info.h"
#include "ui_common.h"

#define TEST_SIZE       (1024 * 1024)  // 1MB - big enough to get a real measurement
#define BLOCK_SIZE      (32 * 1024)    // 32KB blocks, matches typical SD cluster size
#define MIN_RUNS        3
#define MAX_RUNS        7              // only if the first ones are slow or don't agree
#define SPEED_GOOD_KB   2000           // >= 2000 KB/s = thumbs up
#define SPEED_OK_KB     1000           // >= 1000 KB/s = acceptable but not great

static char s_report[4096];
static bool s_test_done = false;

bool has_storage_test_run(void) { return s_test_done; }


typedef struct {
    float write_kbs;
    float read_kbs;
    const char *error;  // NULL if the benchmark finished
} BenchResult;


static bool device_is_accessible(const char *path) {
    DIR *d = opendir(path);
    if (d) { closedir(d); return true; }
    return false;
}


// ---------------------------------------------------------------- how a drive is formatted

typedef struct {
    bool there;          // plugged in
    bool ready;          // and we can use it
    const char *format;  // NULL if we didn't recognize anything on it
    int  cluster_kb;     // only when ready
    bool gpt;            // newer kind of partition table, which the Wii can't read
} DriveInfo;

static DriveInfo s_sd_info, s_usb_info;

static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

// looks at the first sector of a partition
static const char *format_name(const u8 *b) {
    if (!memcmp(b + 3, "EXFAT   ", 8)) return "exFAT";
    if (!memcmp(b + 3, "NTFS    ", 8)) return "NTFS";
    if (!memcmp(b, "WBFS", 4))         return "WBFS";
    if (!memcmp(b + 82, "FAT32", 5))   return "FAT32";
    if (!memcmp(b + 54, "FAT1", 4))    return "FAT16";
    return NULL;
}

// for drives that didn't open. only reads, never writes.
static void read_format(const DISC_INTERFACE *disc, DriveInfo *d) {
    u32 starts[4] = { 0 };
    int i;
    // some big hard drives have 4 KB sectors
    u32 size = __io_usbstorage_sector_size > 4096 ? __io_usbstorage_sector_size : 4096;
    u8 *b = memalign(32, size);
    if (!b) return;
    memset(b, 0, size);

    if (!disc->startup() || !disc->isInserted() || !disc->readSectors(0, 1, b)) goto done;

    // small drives sometimes have no partitions at all
    d->format = format_name(b);
    if (d->format || b[510] != 0x55 || b[511] != 0xAA) goto done;

    for (i = 0; i < 4; i++) {
        const u8 *entry = b + 446 + i * 16;
        if (entry[4]) starts[i] = le32(entry + 8);
        if (entry[4] == 0xEE) d->gpt = true;
    }
    if (d->gpt) {
        if (!disc->readSectors(2, 1, b)) goto done;
        for (i = 0; i < 4; i++) starts[i] = le32(b + i * 128 + 32);
    }

    for (i = 0; i < 4 && !d->format; i++)
        if (starts[i] && disc->readSectors(starts[i], 1, b)) d->format = format_name(b);
done:
    free(b);
}

static DriveInfo open_drive(const char *name, const DISC_INTERFACE *disc) {
    DriveInfo d = { 0 };
    struct statvfs v;
    char path[8];
    snprintf(path, sizeof(path), "%s:/", name);

    if (!device_is_accessible(path)) {
        if (!disc->startup() || !disc->isInserted()) return d;
        d.there = true;
        // it may have been plugged in after WiiMedic started, so try to open it now
        if (!fatMountSimple(name, disc) || !device_is_accessible(path)) {
            read_format(disc, &d);
            return d;
        }
    }

    d.there = d.ready = true;
    d.format = "FAT32";
    if (statvfs(path, &v) == 0) {
        d.cluster_kb = v.f_bsize / 1024;
        if (v.f_blocks < 65525) d.format = "FAT16";  // that's what makes it FAT16
    }
    return d;
}

static bool wrong_format(const DriveInfo *d) {
    return d->there && !d->ready && d->format && strncmp(d->format, "FAT", 3) != 0;
}

// a drive that's plugged in but can't be used
static int show_unusable(const char *name, const DriveInfo *d, char *report, int size) {
    const char *what = d == &s_sd_info ? "SD card" : "USB drive";
    char msg[80];
    if (wrong_format(d)) {
        snprintf(msg, sizeof(msg), "This %s is %s. The Wii needs FAT32.", what, d->format);
        ui_draw_err(msg);
        ui_draw_info("Copy your files off it first, then format it as FAT32");
        if (strcmp(d->format, "exFAT") != 0) ui_draw_info("Some USB loaders can use it the way it is");
        return snprintf(report, size, "%s: Can't be used, it's %s and the Wii needs FAT32\n", name, d->format);
    }
    if (d->format && d->gpt) {
        snprintf(msg, sizeof(msg), "This %s is set up as GPT. The Wii needs MBR.", what);
        ui_draw_err(msg);
        ui_draw_info("Copy your files off it first, then change it to MBR on a PC");
        return snprintf(report, size, "%s: Can't be used, it's GPT and the Wii needs MBR\n", name);
    }
    snprintf(msg, sizeof(msg), "This %s couldn't be opened", what);
    ui_draw_err(msg);
    ui_draw_info("It may be damaged or not formatted. Try it on a computer");
    return snprintf(report, size, "%s: Plugged in, but it couldn't be opened\n", name);
}


// ---------------------------------------------------------------- speed


// path has to end in a slash, like "sd:/".
// looks at the root directory and counts files/folders.
// also checks for /apps since that's the thing everyone actually cares about.
static void show_device_info(const char *name, const char *path, const DriveInfo *info) {
    DIR *d = opendir(path);
    if (!d) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: not accessible", name);
        ui_draw_err(msg);
        return;
    }

    struct dirent *e;
    int files = 0, dirs = 0;
    char buf[64];

    while ((e = readdir(d)) != NULL) {
        struct stat st;
        char full[512];
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(full, sizeof(full), "%s%s", path, e->d_name);
        if (stat(full, &st) == 0) {
            if (S_ISDIR(st.st_mode)) dirs++;
            else files++;
        }
    }
    closedir(d);

    {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s detected", name);
        ui_draw_ok(msg);
    }

    if (info->cluster_kb > 0) snprintf(buf, sizeof(buf), "%s, %d KB clusters", info->format, info->cluster_kb);
    else                      snprintf(buf, sizeof(buf), "%s", info->format);
    ui_draw_kv("Format", buf);

    snprintf(buf, sizeof(buf), "%d files, %d folders", files, dirs);
    ui_draw_kv("Root Contents", buf);

    // check for the apps folder - homebrew users care about this
    {
        char appspath[256];
        snprintf(appspath, sizeof(appspath), "%sapps", path);
        DIR *ad = opendir(appspath);
        if (ad) {
            int app_count = 0;
            struct dirent *ae;
            while ((ae = readdir(ad)) != NULL) {
                if (ae->d_name[0] != '.') app_count++;
            }
            closedir(ad);
            snprintf(buf, sizeof(buf), "%d apps", app_count);
            ui_draw_kv("/apps", buf);
        }
    }
}


// writes or reads the test file once. returns NULL, or what went wrong.
static const char *time_one_run(const char *file, u8 *data, bool writing, float *kbs) {
    const char *failed = writing ? "write error, card may be full or failing"
                                 : "read error, storage may be failing";
    int i;
    FILE *fp = fopen(file, writing ? "wb" : "rb");
    if (!fp) return writing ? "couldn't create a test file (write protected?)"
                            : "couldn't read the test file back";

    u64 t0 = gettime();
    for (i = 0; i < TEST_SIZE / BLOCK_SIZE; i++) {
        size_t n = writing ? fwrite(data, 1, BLOCK_SIZE, fp) : fread(data, 1, BLOCK_SIZE, fp);
        if (n != BLOCK_SIZE) {
            fclose(fp);
            return failed;
        }
    }
    // the last bit is only written out here, so this can fail too
    if (fclose(fp) != 0 && writing) return failed;

    float us = (float)ticks_to_microsecs(gettime() - t0);
    *kbs = us > 0 ? (TEST_SIZE / 1024) * 1000000.0f / us : 0.0f;
    return NULL;
}


// drives pause now and then to tidy up, which can ruin one run. so take the
// middle run instead of the average, and do more before calling anything slow.
static const char *measure(const char *file, u8 *data, bool writing, float *kbs) {
    float runs[MAX_RUNS];  // slowest first
    int n = 0;

    while (n < MAX_RUNS) {
        float speed = 0.0f;
        const char *error = time_one_run(file, data, writing, &speed);
        if (error) return error;

        int i = n++;
        for (; i > 0 && runs[i - 1] > speed; i--) runs[i] = runs[i - 1];
        runs[i] = speed;
        *kbs = runs[n / 2];

        if (n < MIN_RUNS) continue;
        bool agree = runs[n - 1] < runs[0] * 1.5f;
        if (runs[0] > SPEED_GOOD_KB || (agree && *kbs > SPEED_OK_KB)) break;
    }
    return NULL;
}


static BenchResult run_benchmark(const char *name, const char *base) {
    BenchResult res = { 0.0f, 0.0f, NULL };
    char testfile[256];
    int i;
    float write_kbs = 0.0f, read_kbs = 0.0f;
    char buf[128];

    snprintf(testfile, sizeof(testfile), "%s/wiimedic_bench.tmp", base);

    u8 *data = (u8 *)memalign(32, BLOCK_SIZE);
    if (!data) {
        ui_draw_err("Can't allocate benchmark buffer - out of memory?");
        res.error = "out of memory";
        return res;
    }

    // fill with a known pattern so we can theoretically verify reads too
    // (we don't actually verify here but at least the data isn't garbage)
    for (i = 0; i < BLOCK_SIZE; i++)
        data[i] = (u8)(i & 0xFF);

    res.error = measure(testfile, data, true, &write_kbs);
    if (!res.error) {
        res.error = measure(testfile, data, false, &read_kbs);
    }
    remove(testfile);
    free(data);

    if (res.error) {
        snprintf(buf, sizeof(buf), "%s test failed: %s", name, res.error);
        ui_draw_err(buf);
        return res;
    }

    // --- results ---
    const char *wcolor = (write_kbs > SPEED_GOOD_KB) ? UI_BGREEN :
                         (write_kbs > SPEED_OK_KB)   ? UI_BYELLOW : UI_BRED;
    const char *rcolor = (read_kbs  > SPEED_GOOD_KB) ? UI_BGREEN :
                         (read_kbs  > SPEED_OK_KB)   ? UI_BYELLOW : UI_BRED;

    ui_printf("\n");
    snprintf(buf, sizeof(buf), "%.1f KB/s (%.2f MB/s)", write_kbs, write_kbs / 1024.0f);
    ui_draw_kv_color("Write Speed", wcolor, buf);

    snprintf(buf, sizeof(buf), "%.1f KB/s (%.2f MB/s)", read_kbs, read_kbs / 1024.0f);
    ui_draw_kv_color("Read Speed", rcolor, buf);

    if (write_kbs > SPEED_GOOD_KB && read_kbs > SPEED_GOOD_KB) {
        ui_draw_ok("Speed Rating: Excellent - you're good");
    } else if (write_kbs > SPEED_OK_KB && read_kbs > SPEED_OK_KB) {
        ui_draw_warn("Speed Rating: OK - might see occasional load hitches");
    } else {
        ui_draw_err("Speed Rating: Slow - game loading may be affected");
        ui_draw_info("Consider a faster SD card or USB drive");
    }

    res.write_kbs = write_kbs;
    res.read_kbs  = read_kbs;
    return res;
}


static BenchResult s_sd, s_usb;


static int report_result(int rpos, const char *name, const DriveInfo *d, BenchResult res) {
    char format[32];
    snprintf(format, sizeof(format), d->cluster_kb > 0 ? "%s, %d KB clusters" : "%s", d->format, d->cluster_kb);
    if (res.error)
        return rpos + snprintf(s_report + rpos, sizeof(s_report) - rpos,
                               "%s: FAILED - %s (%s)\n", name, res.error, format);
    return rpos + snprintf(s_report + rpos, sizeof(s_report) - rpos,
                           "%s: Write %.2f MB/s, Read %.2f MB/s (%s)\n",
                           name, res.write_kbs / 1024.0f, res.read_kbs / 1024.0f, format);
}


static bool is_slow(BenchResult r) {
    return r.write_kbs <= SPEED_OK_KB || r.read_kbs <= SPEED_OK_KB;
}

// only the ones that fit what's plugged in
static void show_tips(void) {
    const char *tips[3];
    char clusters[80];
    int n = 0, i;

    if (s_usb_info.ready) {
        // there's no way to tell which port it's in, and some loaders only look at one
        if (!is_wii_u())
            tips[n++] = "Use the bottom USB port (closest to console edge)";
        else if (s_usb.error || is_slow(s_usb))
            tips[n++] = "Hard drives need their own power or a Y cable on a Wii U";

        if (s_usb_info.cluster_kb > 0 && s_usb_info.cluster_kb < 32) {
            snprintf(clusters, sizeof(clusters), "32 KB clusters are best for USB loaders. This drive has %d KB",
                     s_usb_info.cluster_kb);
            tips[n++] = clusters;
        }
    }
    if (s_sd_info.ready && !s_sd.error && (s_sd.write_kbs <= SPEED_GOOD_KB || s_sd.read_kbs <= SPEED_GOOD_KB))
        tips[n++] = "Class 10 / UHS-I SD cards are noticeably faster";

    if (n) ui_draw_section("Tips");
    for (i = 0; i < n; i++) ui_draw_info(tips[i]);
}


void run_storage_test(void) {
    int rpos = 0;

    memset(s_report, 0, sizeof(s_report));
    rpos = snprintf(s_report, sizeof(s_report), "=== STORAGE SPEED TEST ===\n");

    s_sd_info  = open_drive("sd",  &__io_wiisd);
    s_usb_info = open_drive("usb", &__io_usbstorage);

    ui_draw_section("SD Card");

    if (s_sd_info.ready) {
        show_device_info("SD Card", "sd:/", &s_sd_info);
        s_sd = run_benchmark("SD Card", "sd:");
        rpos = report_result(rpos, "SD Card", &s_sd_info, s_sd);
    } else if (s_sd_info.there) {
        rpos += show_unusable("SD Card", &s_sd_info, s_report + rpos, sizeof(s_report) - rpos);
    } else {
        ui_draw_warn("SD Card not found");
        ui_draw_info("Insert an SD card and re-run");
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                         "SD Card: Not present\n");
    }

    ui_draw_section("USB Storage");

    if (s_usb_info.ready) {
        show_device_info("USB Drive", "usb:/", &s_usb_info);
        s_usb = run_benchmark("USB Drive", "usb:");
        rpos = report_result(rpos, "USB Drive", &s_usb_info, s_usb);
    } else if (s_usb_info.there) {
        rpos += show_unusable("USB Drive", &s_usb_info, s_report + rpos, sizeof(s_report) - rpos);
    } else {
        ui_draw_info("No USB drive detected (that's fine if you don't have one)");
        if (is_wii_u()) ui_draw_info("Hard drives need their own power or a Y cable on a Wii U");
        else            ui_draw_info("USB must go in the port closest to the edge of the Wii");
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                         "USB: Not present\n");
    }

    show_tips();

    rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos, "\n");

    ui_printf("\n");
    // with nothing to test there's nothing worth keeping, so check again next time
    s_test_done = s_sd_info.ready || s_usb_info.ready;
}


void get_storage_test_report(char *buf, int bufsize) {
    strncpy(buf, s_report, bufsize - 1);
    buf[bufsize - 1] = '\0';
}


void get_storage_finding(Finding *f) {
    bool has_sd   = s_sd_info.ready, has_usb = s_usb_info.ready;
    bool sd_bad   = has_sd  && s_sd.error;
    bool usb_bad  = has_usb && s_usb.error;
    bool sd_slow  = has_sd  && is_slow(s_sd);
    bool usb_slow = has_usb && is_slow(s_usb);
    bool sd_wrong = wrong_format(&s_sd_info);

    if (sd_bad || usb_bad)
        set_finding(f, sd_bad ? 1 : 2, FIND_BAD, sd_bad ? "Your SD card failed the test" : "Your USB drive failed the test",
                    "It may be full, locked or dying. Back it up.");
    else if (sd_wrong || wrong_format(&s_usb_info))
        set_finding(f, sd_wrong ? 10 : 11, FIND_WARN, sd_wrong ? "Your SD card isn't FAT32" : "Your USB drive isn't FAT32",
                    "Most homebrew needs FAT32. Back it up, then reformat it.");
    else if ((s_sd_info.there && !has_sd) || (s_usb_info.there && !has_usb))
        set_finding(f, s_sd_info.there && !has_sd ? 12 : 13, FIND_WARN,
                    s_sd_info.there && !has_sd ? "Couldn't open your SD card" : "Couldn't open your USB drive",
                    "Open this to see what went wrong.");
    else if (sd_slow && usb_slow)
        set_finding(f, 3, FIND_WARN, "Your SD card and USB drive are slow", "Games and apps can take longer to load.");
    else if (sd_slow || usb_slow)
        set_finding(f, sd_slow ? 4 : 5, FIND_WARN, sd_slow ? "Your SD card is slow" : "Your USB drive is slow",
                    "Games and apps can take longer to load.");
    else if (has_sd && has_usb)
        set_finding(f, 6, FIND_OK, "SD and USB work well", "");
    else if (has_sd || has_usb)
        set_finding(f, has_sd ? 7 : 8, FIND_OK, has_sd ? "SD card works well" : "USB drive works well", "");
    else
        set_finding(f, 9, FIND_NOTE, "No SD card or USB drive", "");
}


// 10 KB/s steps are plenty
static void share_drive(const DriveInfo *d, const BenchResult *r) {
    share_put(!d->there ? 0 : !d->ready ? 3 : r->error ? 2 : 1, 2);
    if (!d->ready || r->error) return;
    share_put((u32)(r->write_kbs / 10), 12);
    share_put((u32)(r->read_kbs / 10), 12);
}

void share_storage(void) {
    share_drive(&s_sd_info,  &s_sd);
    share_drive(&s_usb_info, &s_usb);
}
