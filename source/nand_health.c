// nand_health.c
// scans the Wii NAND, reports usage, and gives it a health score out of 100.
// the health score is a bit made up but it gives people a quick summary
// without having to read through all the raw numbers.

#include <gccore.h>
#include <ogc/isfs.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "findings.h"
#include "nand_health.h"
#include "share.h"
#include "ui_common.h"

// Wii NAND layout: 512MB flash, 32768 clusters at 16KB each, 6143 inodes max.
// these are fixed hardware limits, not filesystem limits.
#define NAND_TOTAL_CLUSTERS 32768
#define NAND_TOTAL_INODES   6143

// bad blocks are 8 clusters each. NAND chips are allowed to ship with some,
// up to about 80 on this size, so only complain above that.
#define CLUSTERS_PER_BLOCK  8
#define BAD_BLOCKS_WARN     80

// what ISFS_GetStats fills in (7 words, see wiibrew /dev/fs)
typedef struct {
    u32 cluster_size;
    u32 free_clusters;
    u32 used_clusters;
    u32 bad_clusters;
    u32 reserved_clusters;
    u32 free_inodes;
    u32 used_inodes;
} NandStats;

static u32  s_used_blocks   = 0;
static u32  s_free_blocks   = 0;
static u32  s_used_inodes   = 0;
static u32  s_free_inodes   = 0;
static u32  s_bad_blocks    = 0;
static u32  s_reserved      = 0;      // clusters the filesystem keeps for itself
static bool s_stats_valid   = false;  // true if bad/reserved counts are real
static int  s_health_score  = -1;     // -1 = no score
static char s_health_status[64] = "Not checked";
static int  s_title_count   = 0;
static int  s_ticket_count  = 0;
static bool s_nand_run      = false;
static int  s_import_count  = 0;      // leftovers from installs that didn't finish
static bool s_usage_valid   = false;  // false if we couldn't read the space usage


bool has_nand_health_run(void) { return s_nand_run; }


// counts entries in a NAND directory. returns -1 if access is denied
// (which happens on /sys pretty much always unless you're running a very
// permissive cIOS)
static int count_nand_entries(const char *path) {
    char pbuf[ISFS_MAXPATH] ATTRIBUTE_ALIGN(32);
    u32 count = 0;

    strncpy(pbuf, path, ISFS_MAXPATH - 1);
    pbuf[ISFS_MAXPATH - 1] = '\0';

    s32 ret = ISFS_ReadDir(pbuf, NULL, &count);
    if (ret < 0) return -1;
    return (int)count;
}


// reads how full the NAND is. ISFS_GetStats covers the whole chip and also
// knows about bad blocks. if that fails, ISFS_GetUsage gives the USED counts
// for a path (used, not free!) and we work out the rest from the totals.
static s32 read_usage(void) {
    static u8 raw[64] ATTRIBUTE_ALIGN(32);
    NandStats st;
    s32 ret;

    s_usage_valid = s_stats_valid = false;
    s_used_blocks = s_free_blocks = s_used_inodes = s_free_inodes = 0;
    s_bad_blocks  = s_reserved    = 0;

    memset(raw, 0, sizeof(raw));
    ret = ISFS_GetStats(raw);
    if (ret >= 0) {
        memcpy(&st, raw, sizeof(st));
        u64 clusters = (u64)st.free_clusters + st.used_clusters +
                       st.bad_clusters + st.reserved_clusters;
        u64 inodes   = (u64)st.free_inodes + st.used_inodes;
        // make sure it adds up to a NAND before trusting it
        if (st.used_clusters > 0 && clusters <= NAND_TOTAL_CLUSTERS &&
            st.used_inodes > 0 && inodes <= NAND_TOTAL_INODES + 1) {
            s_used_blocks = st.used_clusters;
            s_free_blocks = st.free_clusters;
            s_used_inodes = st.used_inodes;
            s_free_inodes = st.free_inodes;
            s_bad_blocks  = (st.bad_clusters + CLUSTERS_PER_BLOCK - 1) / CLUSTERS_PER_BLOCK;
            s_reserved    = st.reserved_clusters;
            s_usage_valid = s_stats_valid = true;
            return 0;
        }
    }

    u32 used_clusters = 0, used_inodes = 0;
    ret = ISFS_GetUsage("/", &used_clusters, &used_inodes);
    if (ret < 0) return ret;
    if (used_clusters == 0 || used_clusters > NAND_TOTAL_CLUSTERS ||
        used_inodes == 0   || used_inodes > NAND_TOTAL_INODES)
        return -1;

    s_used_blocks = used_clusters;
    s_free_blocks = NAND_TOTAL_CLUSTERS - used_clusters;
    s_used_inodes = used_inodes;
    s_free_inodes = NAND_TOTAL_INODES - used_inodes;
    s_usage_valid = true;
    return 0;
}


void run_nand_health(void) {
    s32 ret;
    float cluster_pct = 0.0f, inode_pct = 0.0f;

    ui_printf("\n");

    ret = ISFS_Initialize();
    bool we_opened = (ret >= 0);
    if (ret < 0 && ret != -105) { // -105 = already initialized
        ui_draw_err("Failed to initialize ISFS");
        char msg[64];
        snprintf(msg, sizeof(msg), "Error code: %d", ret);
        ui_draw_info(msg);
        ui_draw_warn("Try running on IOS58 or a cIOS that allows NAND access");
        s_health_score = -1;
        strcpy(s_health_status, "NAND could not be opened");
        return;
    }

    ret = read_usage();
    if (ret < 0) {
        // not fatal, we can still do the dir scan,
        // but we must NOT compute a health score from zero data.
        char errmsg[80];
        snprintf(errmsg, sizeof(errmsg), "Couldn't read NAND usage (%d) - space data unavailable", ret);
        ui_draw_warn(errmsg);
    }

    // percentages are out of what files can actually use
    u32 cluster_total = s_used_blocks + s_free_blocks;
    u32 inode_total   = s_used_inodes + s_free_inodes;

    if (s_usage_valid) {
        char buf[64];

        ui_draw_section("NAND Storage Usage");

        // 16 KB per cluster, convert to MB for display
        snprintf(buf, sizeof(buf), "%u clusters (%.1f MB)",
                 s_used_blocks, (float)s_used_blocks * 16.0f / 1024.0f);
        ui_draw_kv("Used", buf);

        snprintf(buf, sizeof(buf), "%u clusters (%.1f MB)",
                 s_free_blocks, (float)s_free_blocks * 16.0f / 1024.0f);
        ui_draw_kv("Free", buf);

        ui_printf("\n   Cluster Usage:\n");
        ui_draw_bar(s_used_blocks, cluster_total, 40);

        snprintf(buf, sizeof(buf), "%u / %u", s_used_inodes, inode_total);
        ui_draw_kv("Inodes Used", buf);

        snprintf(buf, sizeof(buf), "%u", s_free_inodes);
        ui_draw_kv("Inodes Free", buf);

        ui_printf("\n   Inode Usage:\n");
        ui_draw_bar(s_used_inodes, inode_total, 40);

        ui_draw_section("NAND Chip");
        if (s_stats_valid) {
            snprintf(buf, sizeof(buf), "%u", s_bad_blocks);
            ui_draw_kv_color("Bad Blocks",
                             s_bad_blocks > BAD_BLOCKS_WARN ? UI_BYELLOW : UI_BGREEN, buf);
            snprintf(buf, sizeof(buf), "%u clusters", s_reserved);
            ui_draw_kv("Reserved", buf);
            if (s_bad_blocks > BAD_BLOCKS_WARN)
                ui_draw_warn("More bad blocks than normal - make a NAND backup");
            else if (s_bad_blocks > 0)
                ui_draw_info("A few bad blocks are normal, the Wii skips them");
        } else {
            ui_draw_kv("Bad Blocks", "Couldn't read");
        }
    }

    ui_draw_section("NAND Directory Scan");
    {
        int sys_cnt    = count_nand_entries("/sys");
        int ticket_cnt = count_nand_entries("/ticket");
        int title_cnt  = count_nand_entries("/title");
        int shared_cnt = count_nand_entries("/shared1");
        int tmp_cnt    = count_nand_entries("/tmp");
        int import_cnt = count_nand_entries("/import");
        char buf[64];

        s_title_count  = title_cnt;
        s_ticket_count = ticket_cnt;
        s_import_count = import_cnt;

        if (sys_cnt >= 0) {
            snprintf(buf, sizeof(buf), "%d entries", sys_cnt);
            ui_draw_kv("/sys", buf);
        } else {
            ui_draw_kv_color("/sys", UI_BRED, "Access denied (normal)");
        }

        if (ticket_cnt >= 0) {
            snprintf(buf, sizeof(buf), "%d title ticket groups", ticket_cnt);
            ui_draw_kv("/ticket", buf);
        }

        if (title_cnt >= 0) {
            snprintf(buf, sizeof(buf), "%d title categories", title_cnt);
            ui_draw_kv("/title", buf);
        }

        if (shared_cnt >= 0) {
            snprintf(buf, sizeof(buf), "%d shared contents", shared_cnt);
            ui_draw_kv("/shared1", buf);
        }

        if (tmp_cnt >= 0) {
            snprintf(buf, sizeof(buf), "%d entries", tmp_cnt);
            ui_draw_kv("/tmp", buf);
            if (tmp_cnt > 10)
                ui_draw_warn("/tmp has a lot of files - interrupted install maybe?");
        }

        // /import being non-empty means something got interrupted mid-install.
        // not dangerous on its own but worth flagging.
        if (import_cnt > 0) {
            snprintf(buf, sizeof(buf), "%d entries", import_cnt);
            ui_draw_kv_color("/import", UI_BYELLOW, buf);
            ui_draw_warn("Import dir not empty - looks like an install got interrupted");
        } else if (import_cnt == 0) {
            ui_draw_kv_color("/import", UI_BGREEN, "Empty (good)");
        }

        // health score calculation. completely arbitrary thresholds but
        // they seem reasonable. dock points for high usage and leftover junk.
        // skip the score entirely if the usage read failed - zeroed-out usage
        // data would produce a bogus perfect 100/100 score.
        if (s_usage_valid) {
            s_health_score = 100;
            cluster_pct = (float)s_used_blocks * 100.0f / (float)cluster_total;
            inode_pct   = (float)s_used_inodes * 100.0f / (float)inode_total;

            if      (cluster_pct > 95.0f) s_health_score -= 30;
            else if (cluster_pct > 85.0f) s_health_score -= 15;
            else if (cluster_pct > 75.0f) s_health_score -= 5;

            if      (inode_pct > 95.0f)   s_health_score -= 30;
            else if (inode_pct > 85.0f)   s_health_score -= 15;
            else if (inode_pct > 75.0f)   s_health_score -= 5;

            if (import_cnt > 0) s_health_score -= 10;
            if (tmp_cnt > 10)   s_health_score -= 5;
            if (s_bad_blocks > BAD_BLOCKS_WARN) s_health_score -= 25;
            if (s_health_score < 0) s_health_score = 0;
        } else {
            // mark score as unavailable so the report doesn't mislead
            s_health_score = -1;
            strcpy(s_health_status, "N/A - space data unavailable");
        }
    }

    {
        char msg[128];
        if (s_health_score < 0) {
            // usage read failed - can't give a meaningful score
            ui_printf("\n");
            ui_draw_warn("NAND Health Score: N/A (space data unavailable)");
        } else if (s_health_score >= 80) {
            strcpy(s_health_status, "GOOD");
            snprintf(msg, sizeof(msg), "NAND Health Score: %d/100 - %s", s_health_score, s_health_status);
            ui_printf("\n");
            ui_draw_ok(msg);
        } else if (s_health_score >= 50) {
            strcpy(s_health_status, "FAIR - keep an eye on it");
            snprintf(msg, sizeof(msg), "NAND Health Score: %d/100 - %s", s_health_score, s_health_status);
            ui_printf("\n");
            ui_draw_warn(msg);
        } else {
            strcpy(s_health_status, "POOR - action recommended");
            snprintf(msg, sizeof(msg), "NAND Health Score: %d/100 - %s", s_health_score, s_health_status);
            ui_printf("\n");
            ui_draw_err(msg);
        }
    }

    if (s_usage_valid && cluster_pct > 85.0f)
        ui_draw_info("Lots of NAND used - consider deleting unused channels");
    if (s_usage_valid && inode_pct > 85.0f)
        ui_draw_info("Running low on inodes - lots of small files on NAND");

    ui_printf("\n");

    if (we_opened) ISFS_Deinitialize();
    s_nand_run = true;
}


void get_nand_health_report(char *buf, int bufsize) {
    char bad[32], titles[16], tickets[16];

    // -1 means the Wii wouldn't let us look in that folder
    if (s_title_count >= 0) snprintf(titles, sizeof(titles), "%d", s_title_count);
    else                    strcpy(titles, "No access");
    if (s_ticket_count >= 0) snprintf(tickets, sizeof(tickets), "%d", s_ticket_count);
    else                     strcpy(tickets, "No access");

    if (s_stats_valid) snprintf(bad, sizeof(bad), "%u", s_bad_blocks);
    else               strcpy(bad, "N/A");

    if (s_health_score < 0) {
        snprintf(buf, bufsize,
                 "=== NAND HEALTH CHECK ===\n"
                 "Clusters Used:       N/A\n"
                 "Clusters Free:       N/A\n"
                 "Inodes Used:         N/A\n"
                 "Inodes Free:         N/A\n"
                 "Title Categories:    %s\n"
                 "Ticket Groups:       %s\n"
                 "Health Score:        N/A\n"
                 "Status:              %s\n"
                 "\n",
                 titles, tickets, s_health_status);
    } else {
        snprintf(buf, bufsize,
                 "=== NAND HEALTH CHECK ===\n"
                 "Clusters Used:       %u / %u\n"
                 "Clusters Free:       %u\n"
                 "Inodes Used:         %u / %u\n"
                 "Inodes Free:         %u\n"
                 "Bad Blocks:          %s\n"
                 "Title Categories:    %s\n"
                 "Ticket Groups:       %s\n"
                 "Health Score:        %d/100\n"
                 "Status:              %s\n"
                 "\n",
                 s_used_blocks, s_used_blocks + s_free_blocks, s_free_blocks,
                 s_used_inodes, s_used_inodes + s_free_inodes, s_free_inodes,
                 bad,
                 titles, tickets,
                 s_health_score, s_health_status);
    }
}


void get_nand_finding(Finding *f) {
    u32 clusters = s_used_blocks + s_free_blocks;
    u32 inodes   = s_used_inodes + s_free_inodes;

    if (s_health_score < 0)
        set_finding(f, 1, FIND_WARN, "Couldn't read the Wii's memory", "Open this to see what went wrong.");
    else if (s_bad_blocks > BAD_BLOCKS_WARN)
        set_finding(f, 2, FIND_BAD, "The Wii's memory is wearing out", "It has a lot of bad blocks. Make a NAND backup soon.");
    else if (s_used_blocks * 100.0f > clusters * 85.0f)
        set_finding(f, 3, FIND_WARN, "The Wii's memory is almost full", "Delete channels or saves you don't need.");
    else if (s_used_inodes * 100.0f > inodes * 85.0f)
        set_finding(f, 4, FIND_WARN, "Too many files in the Wii's memory", "Delete channels you don't need to free some up.");
    else if (s_import_count > 0)
        set_finding(f, 5, FIND_WARN, "An install didn't finish", "Try installing the last channel or WAD again.");
    else
        set_finding(f, 6, FIND_OK, "Wii memory is healthy", "");
}


void share_nand(void) {
    u32 clusters = s_used_blocks + s_free_blocks;
    u32 inodes   = s_used_inodes + s_free_inodes;
    share_put(s_health_score < 0 ? 127 : s_health_score, 7);
    share_put(clusters ? s_used_blocks * 100 / clusters : 127, 7);
    share_put(inodes ? s_used_inodes * 100 / inodes : 127, 7);
    share_put(s_stats_valid ? s_bad_blocks : 4095, 12);
    share_put(s_import_count > 0 ? s_import_count : 0, 4);  // -1 = no access
}
