// network_test.c
// tests the WiFi module, grabs IP config, checks internet connectivity,
// and scans for nearby access points.
//
// the order here matters a lot. net_init() and WD_Init() both need the
// WiFi hardware and they will fight each other if you run them at the same time.
// the flow is: net_init -> get IP -> net_deinit -> WD_Init -> card info + AP scan
// -> WD_Deinit -> retry net_init if first attempt failed.
// it's annoying but it's the only way to get both pieces of info reliably.

#include <errno.h>
#include <gccore.h>
#include <network.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/wd.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "findings.h"
#include "network_test.h"
#include "share.h"
#include "system_info.h"
#include "ui_common.h"
#include "update.h"

#define MAX_SCAN_APS  32
#define SCAN_BUF_SIZE 4096

// these may or may not be defined in your libogc version
#ifndef CAPAB_SECURED_FLAG
#define CAPAB_SECURED_FLAG 0x0010
#endif
#ifndef IEID_SECURITY
#define IEID_SECURITY 48
#endif
#ifndef AOSSAPScan
#define AOSSAPScan 3  // scan-only WD init mode, doesn't need NCD lock
#endif

static char s_report[8192];
static bool s_wifi_ok      = false;
static bool s_wd_ok        = false;
static bool s_ip_ok        = false;
static char s_ip_str[32]   = "N/A";
static char s_ip_range[16] = "N/A";  // for the report, which gets posted online
static bool s_test_done    = false;
static bool s_wdinfo_valid = false;
static int  s_ap_count     = 0;
static bool s_online       = false;  // got through to the internet
static bool s_module_ok    = false;
static s32  s_last_err     = 0;

// these buffers go to IOS over IPC so they need to be 32-byte aligned.
// the guard buffers on either side are there to catch any overruns.
// probably paranoid but i've seen weird memory corruption from IOS calls before.
static u8     s_wd_guard1[64]            __attribute__((aligned(32), unused));
static WDInfo s_wdinfo                   __attribute__((aligned(32)));
static u8     s_wd_guard2[64]            __attribute__((aligned(32), unused));
static u8     s_scan_buf[SCAN_BUF_SIZE]  __attribute__((aligned(32)));

// net_init can block for several seconds, so we run it on a thread.
// otherwise the screen just freezes and people think it crashed.
static lwp_t          s_net_thread;
static u8             s_net_stack[8192]  __attribute__((aligned(32)));
static s32            s_net_ret;
static volatile bool  s_net_done;

static void *net_init_thread(void *arg) {
    (void)arg;
    s_net_ret  = net_init();
    s_net_done = true;
    return NULL;
}


bool has_network_test_run(void) { return s_test_done; }


static void ip_to_str(u32 ip, char *buf, size_t sz) {
    snprintf(buf, sz, "%d.%d.%d.%d",
             (ip >> 24) & 0xFF, (ip >> 16) & 0xFF,
             (ip >>  8) & 0xFF,  ip        & 0xFF);
}

static void mac_to_str(const u8 *mac, char *buf, size_t sz) {
    snprintf(buf, sz, "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}


static const char *security_str(BSSDescriptor *bss) {
    if (!(bss->Capabilities & CAPAB_SECURED_FLAG)) return "Open";
    if (WD_GetIELength(bss, IEID_SECURITY) > 0)    return "WPA2";
    return "WEP/WPA";
}

// tries a TCP connect to a known host. measures how long it takes.
// we use this to check if the internet is actually reachable, not just that
// we got an IP (DHCP can hand you an address even with no route to the internet)
static bool test_tcp(const char *label, u32 host_ip, u16 port) {
    s32 sock = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) {
        ui_draw_err("Socket creation failed - this shouldn't happen");
        return false;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(port);
    addr.sin_addr.s_addr = htonl(host_ip);

    u64 t0 = gettime();
    s32 ret = net_connect(sock, (struct sockaddr *)&addr, sizeof(addr));
    float ms = (float)ticks_to_millisecs(gettime() - t0);
    net_close(sock);

    char buf[128];
    if (ret >= 0) {
        snprintf(buf, sizeof(buf), "%s: Connected (%.0f ms)", label, ms);
        ui_draw_ok(buf);
        return true;
    } else {
        snprintf(buf, sizeof(buf), "%s: Failed (error %d)", label, ret);
        ui_draw_err(buf);
        return false;
    }
}


static void wait_frames(int n) {
    int i;
    for (i = 0; i < n; i++) VIDEO_WaitVSync();
}


// figures out how long each BSS descriptor entry is in the scan buffer.
// the length field is in 2-byte units when nonzero, otherwise we calculate it.
static u16 bss_entry_len(BSSDescriptor *bss) {
    if (bss->length != 0)
        return (u16)(bss->length * 2);
    // fallback: IEs_length + fixed header size, rounded up to 2
    u16 base = (u16)(bss->IEs_length + 0x3E);
    return (base % 2 == 0) ? base : base + 1;
}


// the font only has plain letters, so anything else becomes one ? each
static void copy_ssid(char *out, const BSSDescriptor *bss) {
    int i, n = 0;
    for (i = 0; i < bss->SSIDLength; i++) {
        u8 c = bss->SSID[i];
        if ((c & 0xC0) == 0x80) continue;  // the rest of the letter before it
        out[n++] = c >= 32 && c < 127 ? c : '?';
    }
    out[n] = '\0';
    if (n == 0) strcpy(out, "(Hidden)");
}


// one network, on screen and in the report.
// names and BSSIDs must never go in the report. people post it online, and a
// BSSID can be looked up to find where someone lives. same for the Wii's MAC.
static int show_ap(BSSDescriptor *bss, int rpos) {
    static const char *const names[] = { "Weak", "Fair", "Good", "Strong" };
    u8 sig = WD_GetRadioLevel(bss);
    const char *level = names[sig > 3 ? 3 : sig], *security = security_str(bss);
    char ssid[33], value[64];

    copy_ssid(ssid, bss);
    snprintf(value, sizeof(value), "%s, channel %d, %s", level, bss->channel, security);
    ui_draw_kv_color(ssid, sig >= 2 ? UI_BGREEN : sig == 1 ? UI_BYELLOW : UI_BRED, value);

    return rpos + snprintf(s_report + rpos, sizeof(s_report) - rpos,
                           "  Ch:%d  Signal:%s  %s\n", bss->channel, level, security);
}


// parses the scan results buffer and prints each AP.
// the buffer format varies by IOS version which is delightful.
// we try the "2-byte count then descriptors" format first, fall back to
// walking by bss->length if that turns up nothing.
static int parse_and_display_aps(int *rpos_ptr, u8 *buf, s32 scan_ret) {
    int rpos = *rpos_ptr;
    int count = 0;
    u8 *ptr = buf;
    u8 *end = buf + SCAN_BUF_SIZE;

    rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                     "\n--- Nearby Access Points ---\n");

    if (scan_ret < 0) {
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                         "  AP scan failed (error %d)\n", (int)scan_ret);
        *rpos_ptr = rpos;
        return -1;
    }

    // format A: [count_hi, count_lo] followed by BSSDescriptor array
    if (ptr + 2 <= end) {
        u16 n = (u16)((ptr[0] << 8) | ptr[1]);
        ptr += 2;

        if (n > 0 && n <= 64) {
            int i;
            for (i = 0; i < n && ptr < (end - sizeof(BSSDescriptor)) && count < MAX_SCAN_APS; i++) {
                BSSDescriptor *bss = (BSSDescriptor *)ptr;
                u16 entry_len;

                if (bss->SSIDLength > 32) {
                    entry_len = sizeof(BSSDescriptor);
                } else {
                    entry_len = bss_entry_len(bss);
                    if (entry_len < sizeof(BSSDescriptor))
                        entry_len = sizeof(BSSDescriptor);
                }

                if (ptr + entry_len > end) break;

                // skip zero BSSIDs (padding / uninitialized entries)
                if (!bss->BSSID[0] && !bss->BSSID[1] && !bss->BSSID[2] &&
                    !bss->BSSID[3] && !bss->BSSID[4] && !bss->BSSID[5]) {
                    ptr += entry_len;
                    continue;
                }

                rpos = show_ap(bss, rpos);
                count++;
                ptr += entry_len;
            }
        }
    }

    // format B fallback: no leading count, stride from bss_entry_len().
    // IMPORTANT: bss_entry_len() doubles bss->length because the field is in
    // 2-byte units. do NOT use bss->length directly as a byte stride here —
    // that was the original bug that caused mis-aligned reads in this path.
    if (count == 0) {
        ptr = buf;
        while (ptr < (end - sizeof(BSSDescriptor)) && count < MAX_SCAN_APS) {
            BSSDescriptor *bss = (BSSDescriptor *)ptr;
            if (bss->length == 0 || bss->SSIDLength > 32)
                break;

            u16 entry_len = bss_entry_len(bss);
            if (entry_len < sizeof(BSSDescriptor))
                entry_len = sizeof(BSSDescriptor);
            if (ptr + entry_len > end) break;

            if (!bss->BSSID[0] && !bss->BSSID[1] && !bss->BSSID[2] &&
                !bss->BSSID[3] && !bss->BSSID[4] && !bss->BSSID[5]) {
                ptr += entry_len;
                continue;
            }

            rpos = show_ap(bss, rpos);
            count++;
            ptr += entry_len;
        }
    }

    if (count == 0) {
        ui_draw_warn("No access points found");
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos, "  (none found)\n");
    } else {
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "Found %d access point(s)", count);
        ui_draw_ok(tmp);
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                         "  %d found. Names are left out so this is safe to share.\n", count);
    }

    *rpos_ptr = rpos;
    return count;
}


// runs IP acquisition and connectivity tests.
// split into its own function so we can call it from two places
// (initial attempt and the retry after WD releases the radio)
static bool run_connectivity(void) {
    u32 ip = net_gethostip();
    if (ip == 0) {
        ui_draw_section("IP Configuration");
        ui_draw_err("No IP address - DHCP failed or not connected");
        return false;
    }

    u8 a = (ip >> 24) & 0xFF, b = (ip >> 16) & 0xFF;
    s_ip_ok = true;
    ip_to_str(ip, s_ip_str, sizeof(s_ip_str));
    snprintf(s_ip_range, sizeof(s_ip_range), "%d.%d.x.x", a, b);

    ui_draw_section("IP Configuration");
    ui_draw_kv("IP Address", s_ip_str);
    ui_draw_kv("Config", "DHCP");

    if      (a == 192 && b == 168)              ui_draw_ok("Private range 192.168.x.x");
    else if (a == 10)                           ui_draw_ok("Private range 10.x.x.x");
    else if (a == 172 && b >= 16 && b <= 31)    ui_draw_ok("Private range 172.16-31.x.x");
    else if (a == 169 && b == 254)              ui_draw_warn("169.254.x.x - link-local, DHCP probably failed");

    ui_draw_section("Connectivity Tests");

    // test against Google DNS port 53 and Cloudflare HTTP port 80.
    // these are pretty reliable targets - if both fail the internet is definitely not working.
    bool dns_ok  = test_tcp("Google DNS (8.8.8.8:53)",  0x08080808, 53);
    bool http_ok = test_tcp("Cloudflare (1.1.1.1:80)",  0x01010101, 80);
    ui_printf("\n");

    if (dns_ok && http_ok) {
        ui_draw_ok("Internet: FULL connectivity");
        ui_draw_info("Wiimmfi, WiiLink, RiiConnect24 should all work");
    } else if (dns_ok || http_ok) {
        ui_draw_warn("Internet: PARTIAL - some things may not work");
    } else {
        ui_draw_err("Internet: NONE - WiFi connected but no internet");
        ui_draw_warn("Check your router or ISP");
    }

    s_online = dns_ok || http_ok;
    if (s_online) {
        char msg[64];
        update_check();
        if (update_version()[0]) {
            snprintf(msg, sizeof(msg), "WiiMedic %s is out, get it from the Open Shop Channel", update_version());
            ui_draw_warn(msg);
        }
    }
    return s_online;
}


// spawns the net_init thread and waits for it to finish.
// returns whatever net_init returned, or a large negative on thread failure.
static s32 do_net_init(void) {
    s_net_done = false;
    s32 tc = LWP_CreateThread(&s_net_thread, net_init_thread, NULL,
                               s_net_stack, sizeof(s_net_stack), 64);
    if (tc < 0) {
        // couldn't create thread - bail out instead of spinning forever
        ui_draw_err("Failed to create net_init thread");
        return tc;
    }
    while (!s_net_done) VIDEO_WaitVSync();
    return s_net_ret;
}


// WD_GetInfo in libogc ignores the error from IOS and says it worked either
// way, so a failed read looks like random card info. this asks IOS directly.
// WD_Init has to be closed first.
static s32 read_card_info(u8 mode, WDInfo *info) {
    static char path[] __attribute__((aligned(32))) = "/dev/net/wd/command";
    static ioctlv vec __attribute__((aligned(32)));

    memset(info, 0, sizeof(*info));
    s32 lock = NCD_LockWirelessDriver();
    s32 ret  = IOS_Open(path, 0x10000 | mode);
    if (ret >= 0) {
        s32 fd = ret;
        s_wd_ok = true;
        wait_frames(30);
        vec.data = info;
        vec.len  = sizeof(*info);
        ret = IOS_Ioctlv(fd, IOCTLV_WD_GET_INFO, 0, 1, &vec);
        IOS_Close(fd);
    }
    NCD_UnlockWirelessDriver(lock);
    return ret;
}


// channel n is bit n in the mask
static bool channel_enabled(const WDInfo *info, int ch) {
    return (info->EnableChannelsMask >> ch) & 1;
}


// does this look like it came from a real card? the channel it's on has to be
// one it's allowed to use, which random data almost never gets right
static bool card_info_ok(const WDInfo *info) {
    static const u8 zero[6] = { 0 };
    if (memcmp(info->MAC, zero, 6) == 0) return false;
    if (info->MAC[0] & 1) return false;  // never set on a real card's address
    if (info->channel < 1 || info->channel > 14) return false;
    return channel_enabled(info, info->channel);
}


// true if the firmware version is normal text. it can be blank or garbage
static bool firmware_ok(const WDInfo *info) {
    int i;
    for (i = 0; i < (int)sizeof(info->version); i++) {
        u8 c = info->version[i];
        if (c == 0) return i > 0;
        if (c < 0x20 || c > 0x7E) return false;
    }
    return false;
}


void run_network_test(void) {
    int rpos = 0;
    s32 last_err = 0;

    memset(s_report, 0, sizeof(s_report));
    memset(&s_wdinfo, 0, sizeof(s_wdinfo));
    memset(s_scan_buf, 0, sizeof(s_scan_buf));
    s_wifi_ok = s_ip_ok = s_wd_ok = s_wdinfo_valid = false;
    s_online = s_module_ok = false;
    s_ap_count = 0;
    strcpy(s_ip_str, "N/A");
    strcpy(s_ip_range, "N/A");

    // write the header with placeholder values that we'll patch in later
    rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                     "=== NETWORK TEST ===\n"
                     "WiiMedic Version:    v%-14s\n"
                     "WiFi Module:         Searching...   \n"
                     "IP Address:          Searching...   \n\n",
                     WIIMEDIC_VERSION);

    // clean slate for the network stack before we try anything
    net_deinit();
    wait_frames(30);

    s32 ret = do_net_init();

    if (ret < 0) {
        last_err = ret;
        char msg[128];
        snprintf(msg, sizeof(msg), "WiFi init failed (error %d)", ret);
        ui_draw_err(msg);
        ui_printf("\n");

        // try to give a useful hint based on the error code
        switch (ret) {
            case -EAGAIN:
                ui_draw_warn("Network stack is busy, try again in a moment");
                break;
            case -6:
                ui_draw_warn("No wireless network configured");
                ui_draw_info(is_wii_u() ? "Set up internet in the Wii U's own settings first"
                                        : "Set up WiFi in Wii System Settings first");
                break;
            case -24:
                ui_draw_warn("Not connected (error -24)");
                ui_draw_info(is_wii_u() ? "Set up internet in the Wii U's own settings"
                                        : "Go to Wii Settings -> Internet -> Connection Settings");
                break;
            case -116:
                ui_draw_warn("Connection timed out (error -116)");
                ui_draw_info("The Wii only supports 2.4GHz networks with WPA2.");
                ui_draw_info("WPA3 and 5GHz are not supported at all.");
                break;
            default:
                ui_draw_warn("Unknown error - WiFi may not be set up");
                break;
        }
        net_deinit();
    } else {
        s_wifi_ok = true;
        ui_draw_ok("WiFi module initialized");
        run_connectivity();
        net_deinit();
    }

    // --- WiFi Card Info + AP Scan ---
    // WD needs the radio free from net_init before it can do anything

    wait_frames(60);
    ui_draw_section("WiFi Card Info");
    ui_printf("\n");

    {
        char mac_str[32];
        char chan_buf[256];
        s32  info_ret;

        // scan mode is what libogc reads this in, mode 0 is the fallback
        info_ret = read_card_info(AOSSAPScan, &s_wdinfo);
        s_wdinfo_valid = info_ret >= 0 && card_info_ok(&s_wdinfo);
        if (!s_wdinfo_valid) {
            wait_frames(30);
            info_ret = read_card_info(0, &s_wdinfo);
            s_wdinfo_valid = info_ret >= 0 && card_info_ok(&s_wdinfo);
        }

        if (!s_wd_ok) {
            ui_draw_err("WiFi driver init failed");
            rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                             "WiFi Driver: FAILED\n");
        } else {
            if (s_wdinfo_valid) {
                int ci, ch_pos = 0;
                bool has_firmware = firmware_ok(&s_wdinfo);
                char value[8];

                mac_to_str(s_wdinfo.MAC, mac_str, sizeof(mac_str));
                ui_draw_kv("MAC Address", mac_str);
                if (has_firmware) {
                    // just the number, the whole thing is too long for the screen
                    char *v = strstr((char *)s_wdinfo.version, "Ver."), number[24];
                    snprintf(number, sizeof(number), "%.*s", v ? (int)strcspn(v + 4, "/ ") : 23,
                             v ? v + 4 : (const char *)s_wdinfo.version);
                    ui_draw_kv("Firmware", number);
                }

                u8 c0 = s_wdinfo.CountryCode[0], c1 = s_wdinfo.CountryCode[1];
                if (c0 >= 'A' && c0 <= 'Z' && c1 >= 'A' && c1 <= 'Z') {
                    snprintf(value, sizeof(value), "%c%c", c0, c1);
                    ui_draw_kv("Country Code", value);
                }

                snprintf(value, sizeof(value), "%d", s_wdinfo.channel);
                ui_draw_kv("Current Channel", value);

                chan_buf[0] = '\0';
                for (ci = 1; ci <= 14; ci++) {
                    if (!channel_enabled(&s_wdinfo, ci)) continue;
                    ch_pos += snprintf(chan_buf + ch_pos, sizeof(chan_buf) - ch_pos,
                                       ch_pos ? ", %d" : "%d", ci);
                }
                ui_draw_kv("Enabled Channels", chan_buf);

                if (has_firmware)
                    rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                                     "Firmware:            %s\n", (const char *)s_wdinfo.version);
                rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                                 "Current Channel:     %d\n"
                                 "Enabled Channels:    %s\n",
                                 s_wdinfo.channel, chan_buf);
            } else if (info_ret < 0) {
                char msg[80];
                snprintf(msg, sizeof(msg), "Couldn't read the card info (error %d)", (int)info_ret);
                ui_draw_warn(msg);
                rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                                 "WiFi Card Info: Couldn't be read (error %d)\n", (int)info_ret);
            } else {
                ui_draw_warn("The card info didn't make sense, so it's not shown");
                rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                                 "WiFi Card Info: Didn't make sense, left out\n");
            }

            // AP scan - some IOS versions specifically need AOSSAPScan mode for this
            ui_draw_section("Nearby Access Points");

            wait_frames(30);
            WD_Init(AOSSAPScan);

            {
                ScanParameters sp;
                WD_SetDefaultScanParameters(&sp);
                sp.MaxChannelTime  = 400;
                sp.ChannelBitmap   = 0x3FFF;  // scan all 14 channels
                memset(s_scan_buf, 0, sizeof(s_scan_buf));

                s32 scan_ret = WD_ScanOnce(&sp, s_scan_buf, sizeof(s_scan_buf));

                // retry once if the results look empty
                if (scan_ret >= 0 && s_scan_buf[0] == 0 && s_scan_buf[1] == 0) {
                    wait_frames(45);
                    scan_ret = WD_ScanOnce(&sp, s_scan_buf, sizeof(s_scan_buf));
                }

                s_ap_count = parse_and_display_aps(&rpos, s_scan_buf, scan_ret);
            }

            // release the driver so net_init can use the hardware again
            WD_Deinit();
            wait_frames(60);
        }
    }

    // if the first net_init failed, try again now that WD has released the radio.
    // error -24 and -116 often succeed on retry once the hardware is fully free.
    if (!s_wifi_ok) {
        ui_draw_section("Network Connectivity (Retry)");
        ui_draw_info("Trying again after WD release...");
        wait_frames(60);
        net_deinit();
        wait_frames(30);

        s32 ret2 = do_net_init();
        if (ret2 >= 0) {
            s_wifi_ok = true;
            ui_draw_ok("Connected on retry!");
            run_connectivity();
            net_deinit();
        } else {
            last_err = ret2;
            char msg[80];
            snprintf(msg, sizeof(msg), "Retry also failed (error %d)", ret2);
            ui_draw_warn(msg);

            if (ret2 == -24)
                ui_draw_info(is_wii_u() ? "Set up internet in the Wii U's own settings first"
                                        : "Configure WiFi in Wii Settings -> Internet first");
            else if (ret2 == -116)
                ui_draw_info("Error -116 = timeout. Router may be rejecting connection.");

            net_deinit();
        }
    }

    // build report connectivity section
    if (s_wifi_ok) {
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                         "\n=== NETWORK CONNECTIVITY ===\nWiFi Status: Connected\n"
                         "IP Address: %s\n", s_ip_range);
    } else {
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                         "\n=== NETWORK CONNECTIVITY ===\nWiFi Status: FAILED (error %d)\n",
                         last_err);
        if (last_err == -24)
            rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                             "  (error -24 = no connection configured in %s)\n",
                             is_wii_u() ? "the Wii U's settings" : "Wii Settings");
        else if (last_err == -116)
            rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                             "  (error -116 = connection timed out)\n");
    }

    if (update_version()[0])
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                         "A newer WiiMedic is out: %s\n", update_version());

    // the driver can start fine even when the module itself is dead, so only
    // call it working if it actually did something
    bool module_ok = s_wifi_ok || s_wdinfo_valid || s_ap_count > 0;
    s_module_ok = module_ok;
    s_last_err  = last_err;
    // a Wii U has a different WiFi card, so this wouldn't mean it's broken there
    if (s_wd_ok && !module_ok && !is_wii_u()) {
        ui_draw_section("WiFi Module");
        ui_draw_err("The WiFi module isn't responding properly");
        ui_draw_info("It gave no valid card info and found no networks.");
        ui_draw_info("It may be loose or broken.");
        rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos,
                         "The WiFi module gave no valid card info and found no networks.\n"
                         "It may be loose or broken.\n");
    }

    ui_draw_section("WiFi Notes");
    ui_draw_info("Wii supports 802.11b/g on 2.4GHz only - no 5GHz, no 6GHz");
    ui_draw_info("WPA2-PSK (AES) is the way to go for security");
    ui_draw_info("WPA3, WPA Enterprise, and captive portals won't work");
    ui_draw_info("Wiimmfi needs ports 28910 and 29900-29901 open on your router");

    // patch the header placeholders now that we have final status
    {
        char *p = strstr(s_report, "Searching...   ");
        if (p) {
            char tmp[16];
            snprintf(tmp, sizeof(tmp), "%-14s", module_ok ? "Working" : is_wii_u() ? "Not checked" :
                     !s_wd_ok ? "Failed" : "Not responding");
            memcpy(p, tmp, 14);

            p = strstr(p + 14, "Searching...   ");
            if (p) {
                snprintf(tmp, sizeof(tmp), "%-14s", s_ip_range);
                memcpy(p, tmp, 14);
            }
        }
    }

    rpos += snprintf(s_report + rpos, sizeof(s_report) - rpos, "\n");

    ui_printf("\n");
    s_test_done = true;
}


void get_network_test_report(char *buf, int bufsize) {
    strncpy(buf, s_report, bufsize - 1);
    buf[bufsize - 1] = '\0';
}


void get_network_finding(Finding *f) {
    if (s_online)
        set_finding(f, 1, FIND_OK, "Internet works", "");
    else if (s_wifi_ok)
        set_finding(f, 2, FIND_WARN, "WiFi connects, but there's no internet", "Check your router.");
    else if ((!s_wd_ok || !s_module_ok) && !is_wii_u())
        set_finding(f, 3, FIND_BAD, "The WiFi module isn't responding", "It may be loose or broken.");
    else if (s_last_err == -116)
        set_finding(f, 4, FIND_WARN, "WiFi timed out", "The Wii needs a 2.4 GHz network with WPA2.");
    else
        set_finding(f, 5, FIND_WARN, "Not connected to the internet",
                    is_wii_u() ? "Set it up in the Wii U's own settings."
                               : "Set it up in Wii Settings, under Internet.");
}


void share_network(void) {
    share_put(s_wifi_ok ? 0 : abs(s_last_err), 8);
    share_put(s_ap_count > 0 ? s_ap_count : 0, 6);  // -1 = the scan failed
}
