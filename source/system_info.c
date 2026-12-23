// system_info.c
// pulls hardware/firmware details out of the Wii and displays them
// most of this is just calling libogc functions and formatting the output nicely

#include <dirent.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/isfs.h>
#include <ogc/machine/processor.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "findings.h"
#include "share.h"
#include "system_info.h"
#include "ui_common.h"


#define SM_ID (u64)0x0000000100000002ULL

// ISFS_Initialize returns this if the filesystem was already open.
// kinda annoying that there's no "is it initialized" query, but whatever
#define ISFS_EALREADY -105

// file doesn't exist. anything else (like -102, access denied) means we
// couldn't look, which is not the same as "not there"
#define ISFS_ENOTFOUND -106


// Wii mode on a Wii U starts its Wii Menu through this title. it's always there,
// and a real Wii never has it.
#define BC_NAND_ID (u64)0x0000000100000200ULL

// the Wii U's chip also has CAFE in its ID, but that can only be read when the
// Homebrew Channel gives the app full hardware access
#define HW_AHBPROT   (*(volatile u32 *)0xCD800064)
#define LT_CHIPREVID (*(volatile u32 *)0xCD8005A0)

bool is_wii_u(void) {
    static int answer = -1;
    if (answer < 0) {
        u32 size = 0;
        answer = (ES_GetStoredTMDSize(BC_NAND_ID, &size) >= 0 && size > 0) ||
                 (HW_AHBPROT == 0xFFFFFFFF && (LT_CHIPREVID >> 16) == 0xCAFE);
    }
    return answer;
}


// grabs the content ID that the system menu is currently booting.
// priiloader hooks in here and boots a different content, so if the
// content ID doesn't match the SM's .app we know priiloader is running.
static u32 get_SM_boot_content_id(void) {
    u32 tmd_size = 0;
    if (ES_GetStoredTMDSize(SM_ID, &tmd_size) < 0 || tmd_size == 0)
        return 0;

    signed_blob *stmd = (signed_blob *)memalign(32, (tmd_size + 31) & ~31);
    if (!stmd) return 0;

    u32 content_id = 0;
    if (ES_GetStoredTMD(SM_ID, stmd, tmd_size) >= 0) {
        tmd *t = (tmd *)SIGNATURE_PAYLOAD(stmd);
        u16 boot_index = t->boot_index;
        u16 i;
        for (i = 0; i < t->num_contents; i++) {
            if (t->contents[i].index == boot_index) {
                content_id = t->contents[i].cid;
                break;
            }
        }
    }

    free(stmd);
    return content_id;
}


// checks if priiloader is installed.
// looks for loader.ini or the backup .app file
// that priiloader creates when it installs itself.
// *checked is set to false if something stopped us from looking properly.
static bool detect_priiloader(bool *checked) {
    *checked = false;
    u32 content_id = get_SM_boot_content_id();
    if (content_id == 0) return false;

    s32 isfs_res = ISFS_Initialize();
    bool we_opened_isfs = (isfs_res >= 0);
    if (isfs_res < 0 && isfs_res != ISFS_EALREADY)
        return false;

    *checked = true;
    bool found = false;
    char path[ISFS_MAXPATH];

    // loader.ini existing means priiloader set here
    const char *markers[] = {
        "/title/00000001/00000002/data/loader.ini",
        "/title/00000001/00000002/data/setting.ini"
    };
    int j;
    for (j = 0; j < 2; j++) {
        s32 fd = ISFS_Open(markers[j], ISFS_OPEN_READ);
        if (fd >= 0) {
            found = true;
            ISFS_Close(fd);
            break;
        }
        if (fd != ISFS_ENOTFOUND) *checked = false;
    }

    // if that didn't work, check for the backup SM app priiloader makes
    if (!found) {
        snprintf(path, sizeof(path),
                 "/title/00000001/00000002/content/%08x.app",
                 (unsigned int)(content_id + 0x10000000));
        s32 fd = ISFS_Open(path, ISFS_OPEN_READ);
        if (fd >= 0) {
            found = true;
            ISFS_Close(fd);
        } else if (fd != ISFS_ENOTFOUND) {
            *checked = false;
        }
    }

    if (we_opened_isfs) ISFS_Deinitialize();
    return found;
}


// scans the active SM binary for priiloader's version string.
// it embeds something like "0.10.x" or "v0.x" in the .app file.
// we just scan through the binary looking for the patterns.
// Is it sliyght sketch? yes. Does it work? yes.
static void get_priiloader_version(char *out, int maxlen) {
    strncpy(out, "Unknown", maxlen);

    u32 content_id = get_SM_boot_content_id();
    if (content_id == 0) return;
    // on a Wii U Priiloader sits in a file of its own next to the menu
    if (is_wii_u()) content_id = 0x20000000 | (content_id & 0x0FFFFFFF);

    s32 isfs_res = ISFS_Initialize();
    bool we_opened_isfs = (isfs_res >= 0);

    char path[ISFS_MAXPATH];
    snprintf(path, sizeof(path),
             "/title/00000001/00000002/content/%08x.app",
             (unsigned int)content_id);

    s32 fd = ISFS_Open(path, ISFS_OPEN_READ);
    if (fd >= 0) {
        u8 *buf = memalign(32, 4096);
        if (buf) {
            s32 nbytes;
            bool found = false;
            while (!found && (nbytes = ISFS_Read(fd, buf, 4096)) > 0) {
                int i;
                for (i = 0; i < nbytes - 12; i++) {
                    // match "0.10." (0.10.x era) or "v0." (older versions)
                    if ((buf[i] == '0' && buf[i+1] == '.' && buf[i+2] == '1' &&
                         buf[i+3] == '0' && buf[i+4] == '.') ||
                        (buf[i] == 'v' && buf[i+1] == '0' && buf[i+2] == '.')) {

                        strncpy(out, (char *)&buf[i], maxlen - 1);
                        out[maxlen - 1] = '\0';

                        // strip anything non-printable, binary data lurks here
                        int slen = (int)strnlen(out, maxlen);
                        int k;
                        for (k = 0; k < slen; k++) {
                            if (out[k] < 0x20 || out[k] > 0x7E) {
                                out[k] = '\0';
                                break;
                            }
                        }
                        if ((int)strlen(out) > 3) {
                            found = true;
                            break;
                        }
                    }
                }
            }
            free(buf);
        }
        ISFS_Close(fd);
    }

    if (we_opened_isfs) ISFS_Deinitialize();
}


// BootMii as IOS installs as IOS254. if that title exists, it's likely there.
static bool detect_bootmii_ios(void) {
    u32 tmd_size = 0;
    return (ES_GetStoredTMDSize(0x00000001000000FEULL, &tmd_size) >= 0 && tmd_size > 0);
}


// BootMii as boot2 compatibility is determined by the boot1 hash stored in OTP.
// boot1a and boot1b can be exploited, c and d can't.
// we read the hash directly from the OTP registers in Hollywood.
// returns: 1 = compatible, 0 = not compatible, 2 = unknown hash, -1 = read failed
#define HW_REG_BASE    0xCD000000
#define HW_AHBPROT_OFF 0x064
#define HW_OTPCMD_OFF  0x1ec
#define HW_OTPDATA_OFF 0x1f0
#define OTP_RD_BIT     (1U << 31)

// known boot1 hashes. a/b are exploitable, c/d arent.
static const u8 boot1a_hash[20] = {0xb3,0x0c,0x32,0xb9,0x62,0xc7,0xcd,0x08,0xab,0xe3,
                                    0x3d,0x01,0x5b,0x9b,0x8b,0x1d,0xb1,0x09,0x75,0x44};
static const u8 boot1b_hash[20] = {0xef,0x3e,0xf7,0x81,0x09,0x60,0x8d,0x56,0xdf,0x56,
                                    0x79,0xa6,0xf9,0x2e,0x13,0xf7,0x8b,0xbd,0xdf,0xdf};
static const u8 boot1c_hash[20] = {0xd2,0x20,0xc8,0xa4,0x86,0xc6,0x31,0xd0,0xdf,0x5a,
                                    0xdb,0x31,0x96,0xec,0xbc,0x66,0x87,0x80,0xcc,0x8d};
static const u8 boot1d_hash[20] = {0xf7,0x93,0x06,0x8a,0x09,0xe8,0x09,0x86,0xe2,0xa0,
                                    0x23,0xc0,0xc2,0x3f,0x06,0x14,0x0e,0xd1,0x69,0x74};

static int get_boot1_bootmii_compatible(void) {
    volatile u32 *hw = (volatile u32 *)HW_REG_BASE;

    // AHBPROT has to be fully unlocked to read OTP, otherwise bail out
    if (hw[HW_AHBPROT_OFF / 4] != 0xFFFFFFFF)
        return -1;

    u8 hash[20];
    unsigned int i;
    for (i = 0; i < 5; i++) {
        hw[HW_OTPCMD_OFF / 4] = OTP_RD_BIT | i;

        u32 timeout = 10000;
        while ((hw[HW_OTPCMD_OFF / 4] & OTP_RD_BIT) && timeout > 0) {
            usleep(100);
            timeout--;
        }
        if (timeout == 0) return -1;

        u32 word = hw[HW_OTPDATA_OFF / 4];
        hash[i*4+0] = (u8)(word >> 24);
        hash[i*4+1] = (u8)(word >> 16);
        hash[i*4+2] = (u8)(word >>  8);
        hash[i*4+3] = (u8)word;
    }

    if (memcmp(hash, boot1a_hash, 20) == 0 || memcmp(hash, boot1b_hash, 20) == 0)
        return 1;
    if (memcmp(hash, boot1c_hash, 20) == 0 || memcmp(hash, boot1d_hash, 20) == 0)
        return 0;
    return 2; // probably a region variant
}


// cache the protection info so we don't hammer the filesystem every time
// the report generator calls us
static bool s_cached        = false;
static bool s_has_priiloader= false;
static bool s_prii_checked  = false; // false = couldn't read the files, so unknown
static char s_prii_ver[32]  = "";
static bool s_has_bm_ios    = false;
static int  s_boot1_ok      = -2; // -2 means "haven't checked yet"

static void collect_protection_info(void) {
    if (s_cached) return;
    s_has_priiloader = detect_priiloader(&s_prii_checked);
    if (s_has_priiloader)
        get_priiloader_version(s_prii_ver, sizeof(s_prii_ver));
    s_boot1_ok   = is_wii_u() ? 0 : get_boot1_bootmii_compatible();
    s_has_bm_ios = detect_bootmii_ios();
    s_cached = true;
}


// can BootMii go in boot2 on this Wii? this only says whether it's possible.
// there's no reliable way from here to tell if it's actually installed there.
typedef enum { BOOT2_NO, BOOT2_MAYBE, BOOT2_YES } Boot2Support;

static Boot2Support get_boot2_support(const char **text) {
    u32 boot2_ver = 0;

    if (is_wii_u()) {
        *text = "Not possible on a Wii U";
        return BOOT2_NO;
    }
    if (SYS_GetHollywoodRevision() >= 0x21) {
        *text = "Not possible (late hardware)";
        return BOOT2_NO;
    }
    if (s_boot1_ok == 1) {
        *text = "Possible (boot1a/b)";
        return BOOT2_YES;
    }
    if (s_boot1_ok == 0) {
        *text = "Not possible (boot1c/d)";
        return BOOT2_NO;
    }
    if (s_boot1_ok == 2) {
        *text = "Unknown boot1 version";
        return BOOT2_MAYBE;
    }
    // OTP read failed, guess from boot2 version as a fallback
    if (ES_GetBoot2Version(&boot2_ver) >= 0 && boot2_ver <= 4) {
        *text = "Might be possible";
        return BOOT2_MAYBE;
    }
    *text = "Probably not possible";
    return BOOT2_NO;
}


// can this Wii be rescued if the Wii Menu stops loading?
// only counts things that are installed AND start before the Wii Menu.
// BootMii as IOS doesn't count, it needs a working menu to be launched.
typedef enum { PROTECT_NONE, PROTECT_UNSURE, PROTECT_GOOD } Protection;

static Protection get_protection(void) {
    const char *unused;
    if (s_has_priiloader) return PROTECT_GOOD;
    if (!s_prii_checked) return PROTECT_UNSURE;
    if (get_boot2_support(&unused) != BOOT2_NO) return PROTECT_UNSURE;
    return PROTECT_NONE;
}


static const char *get_region_string(void) {
    switch (CONF_GetRegion()) {
        case CONF_REGION_JP: return "Japan (NTSC-J)";
        case CONF_REGION_US: return "Americas (NTSC-U)";
        case CONF_REGION_EU: return "Europe (PAL)";
        case CONF_REGION_KR: return "South Korea (NTSC-K)";
        case CONF_REGION_CN: return "China";
        default:             return "Unknown";
    }
}

static const char *get_video_mode_string(void) {
    switch (CONF_GetVideo()) {
        case CONF_VIDEO_NTSC:  return "NTSC (480i/480p)";
        case CONF_VIDEO_PAL:   return "PAL (576i/480p)";
        case CONF_VIDEO_MPAL:  return "MPAL (480i/480p)";
        default:               return "Unknown";
    }
}

static const char *get_language_string(void) {
    switch (CONF_GetLanguage()) {
        case CONF_LANG_JAPANESE:    return "Japanese";
        case CONF_LANG_ENGLISH:     return "English";
        case CONF_LANG_GERMAN:      return "German";
        case CONF_LANG_FRENCH:      return "French";
        case CONF_LANG_SPANISH:     return "Spanish";
        case CONF_LANG_ITALIAN:     return "Italian";
        case CONF_LANG_DUTCH:       return "Dutch";
        case CONF_LANG_SIMP_CHINESE:return "Simplified Chinese";
        case CONF_LANG_TRAD_CHINESE:return "Traditional Chinese";
        case CONF_LANG_KOREAN:      return "Korean";
        default:                    return "Unknown";
    }
}

static const char *get_aspect_string(void) {
    switch (CONF_GetAspectRatio()) {
        case CONF_ASPECT_4_3:  return "4:3 (Standard)";
        case CONF_ASPECT_16_9: return "16:9 (Widescreen)";
        default:               return "Unknown";
    }
}

static const char *get_progressive_string(void) {
    s32 v = CONF_GetProgressiveScan();
    if (v > 0)  return "Enabled";
    if (v == 0) return "Disabled";
    return "Unknown";
}


void run_system_info(void) {
    u32 hollywood_ver = SYS_GetHollywoodRevision();
    u32 mem1_size     = SYS_GetArena1Size();
    u32 mem2_size     = SYS_GetArena2Size();
    s32 ios_ver       = IOS_GetVersion();
    s32 ios_rev       = IOS_GetRevision();
    u32 boot2_ver     = 0;
    s32 boot2_ret     = ES_GetBoot2Version(&boot2_ver);
    u32 device_id     = 0;
    char buf[64];

    ES_GetDeviceID(&device_id);

    ui_draw_section("Display Settings");
    ui_draw_kv("Console Region",  get_region_string());
    ui_draw_kv("Video Standard",  get_video_mode_string());
    ui_draw_kv("Language",        get_language_string());
    ui_draw_kv("Aspect Ratio",    get_aspect_string());
    ui_draw_kv("Progressive Scan",get_progressive_string());

    ui_draw_section("Hardware");

    ui_draw_kv("Console", is_wii_u() ? "Wii U in Wii mode (vWii)" : "Wii");

    snprintf(buf, sizeof(buf), "0x%08X", hollywood_ver);
    ui_draw_kv("Hollywood Revision", buf);

    snprintf(buf, sizeof(buf), "%u", device_id);
    ui_draw_kv("Device ID", buf);

    if (boot2_ret >= 0) {
        snprintf(buf, sizeof(buf), "v%u", boot2_ver);
        ui_draw_kv("Boot2 Version", buf);
        if (boot2_ver >= 5 && !is_wii_u())
            ui_draw_warn("Boot2v5+ - BootMii can only run as IOS on this unit");
    }

    ui_draw_section("Memory");

    snprintf(buf, sizeof(buf), "%u KB (%.1f MB)", mem1_size / 1024,
             (float)mem1_size / (1024.0f * 1024.0f));
    ui_draw_kv("MEM1 Arena Free", buf);

    snprintf(buf, sizeof(buf), "%u KB (%.1f MB)", mem2_size / 1024,
             (float)mem2_size / (1024.0f * 1024.0f));
    ui_draw_kv("MEM2 Arena Free", buf);

    ui_draw_kv("MEM1 Total", "24 MB (fixed)");
    ui_draw_kv("MEM2 Total", "64 MB (fixed)");

    ui_draw_section("Firmware");

    snprintf(buf, sizeof(buf), "IOS%d (rev %d)", ios_ver, ios_rev);
    ui_draw_kv("Running IOS", buf);

    // these never change on a Wii but nice to have in a report
    if (!is_wii_u()) {
        ui_draw_kv("CPU",       "Broadway (IBM PowerPC 750CL)");
        ui_draw_kv("CPU Clock", "729 MHz");
        ui_draw_kv("GPU",       "Hollywood (ATI/AMD)");
        ui_draw_kv("GPU Clock", "243 MHz");
    }

    ui_draw_section("Brick Protection");
    {
        const char *boot2_text;
        Boot2Support boot2;
        collect_protection_info();
        boot2 = get_boot2_support(&boot2_text);

        if (s_has_priiloader) {
            ui_draw_kv_color("Priiloader", UI_BGREEN, "Installed");
            ui_draw_kv("Priiloader version", s_prii_ver);
        } else if (!s_prii_checked) {
            ui_draw_kv_color("Priiloader", UI_BYELLOW, "Couldn't check");
        } else {
            ui_draw_kv_color("Priiloader", UI_BRED, "Not found");
        }

        ui_draw_kv_color("BootMii (boot2)", boot2 == BOOT2_YES ? UI_BGREEN : UI_BYELLOW,
                         boot2_text);

        if (s_has_bm_ios)
            ui_draw_kv_color("BootMii (IOS)", UI_BGREEN, "Installed");
        else
            ui_draw_kv_color("BootMii (IOS)", UI_BYELLOW, "Not found");

        ui_printf("\n");
        switch (get_protection()) {
            case PROTECT_GOOD:
                ui_draw_ok("Brick protection: GOOD");
                break;
            case PROTECT_UNSURE:
                ui_draw_warn("Brick protection: NOT SURE");
                if (is_wii_u()) {
                    ui_draw_info("Run the Load Priiloader app from the Homebrew Channel.");
                    ui_draw_info("If Priiloader opens, you're covered.");
                    break;
                }
                ui_draw_info("Hold RESET while turning the Wii on. If Priiloader opens,");
                ui_draw_info("or BootMii shows up by itself, you're covered.");
                ui_draw_info("If neither does, install Priiloader.");
                break;
            default:
                if (is_wii_u()) {
                    // not an error, the Wii U side still works if Wii mode breaks
                    ui_draw_warn("Brick protection: NONE - Priiloader not found");
                    ui_draw_info("Only install Priiloader 0.10.0 or newer on a Wii U.");
                    ui_draw_info("Older versions weren't made for it and can break Wii mode.");
                    break;
                }
                ui_draw_err("Brick protection: NONE - install Priiloader");
                break;
        }
        if (s_has_bm_ios && !s_has_priiloader)
            ui_draw_info("BootMii as IOS can't help if the Wii Menu won't load.");
    }

    ui_printf("\n");
}


// separate function for when the report generator needs the data as a string
void get_system_info_report(char *buf, int bufsize) {
    u32 hollywood_ver = SYS_GetHollywoodRevision();
    u32 mem1_size     = SYS_GetArena1Size();
    u32 mem2_size     = SYS_GetArena2Size();
    s32 ios_ver       = IOS_GetVersion();
    s32 ios_rev       = IOS_GetRevision();
    u32 boot2_ver     = 0;
    s32 boot2_ret     = ES_GetBoot2Version(&boot2_ver);

    collect_protection_info();

    const char *boot2_str;
    get_boot2_support(&boot2_str);

    char prii_str[64];
    if (s_has_priiloader)
        snprintf(prii_str, sizeof(prii_str), "Installed (%s)", s_prii_ver);
    else if (!s_prii_checked)
        strcpy(prii_str, "Couldn't check");
    else
        strcpy(prii_str, "Not found");

    Protection prot = get_protection();
    const char *rating =
        (prot == PROTECT_GOOD)   ? "GOOD" :
        (prot == PROTECT_UNSURE && is_wii_u()) ? "NOT SURE (run Load Priiloader to check)" :
        (prot == PROTECT_UNSURE) ? "NOT SURE (needs Priiloader or BootMii in boot2)" :
        is_wii_u() ? "NONE (on a Wii U, only install Priiloader 0.10.0 or newer)" :
                                   "NONE";

    char boot2_ver_str[16];
    if (boot2_ret >= 0) snprintf(boot2_ver_str, sizeof(boot2_ver_str), "v%u", boot2_ver);
    else                strcpy(boot2_ver_str, "Unknown");

    snprintf(buf, bufsize,
             "=== SYSTEM INFORMATION ===\n"
             "Console:             %s\n"
             "Region:              %s\n"
             "Video Standard:      %s\n"
             "Language:            %s\n"
             "Aspect Ratio:        %s\n"
             "Progressive Scan:    %s\n"
             "Hollywood Revision:  0x%08X\n"
             "Boot2 Version:       %s\n"
             "Running IOS:         IOS%d (rev %d)\n"
             "MEM1 Arena Free:     %u KB\n"
             "MEM2 Arena Free:     %u KB\n"
             "\n"
             "--- Brick Protection ---\n"
             "Priiloader:          %s\n"
             "BootMii (boot2):     %s\n"
             "BootMii (IOS):       %s\n"
             "Protection Rating:   %s\n"
             "\n",
             is_wii_u() ? "Wii U in Wii mode (vWii)" : "Wii",
             get_region_string(), get_video_mode_string(),
             get_language_string(), get_aspect_string(),
             get_progressive_string(), hollywood_ver, boot2_ver_str,
             ios_ver, ios_rev, mem1_size / 1024, mem2_size / 1024,
             prii_str, boot2_str,
             s_has_bm_ios ? "Installed" : "Not found",
             rating);
}


void get_system_finding(Finding *f) {
    collect_protection_info();
    switch (get_protection()) {
        case PROTECT_GOOD:
            set_finding(f, 1, FIND_OK, "Protected by Priiloader", "");
            break;
        case PROTECT_UNSURE:
            set_finding(f, 2, FIND_WARN, "Couldn't check for Priiloader",
                        is_wii_u() ? "Run the Load Priiloader app to see if it opens."
                                   : "Hold Reset while turning the Wii on to see if it opens.");
            break;
        default:
            // a broken Wii mode can be fixed from the Wii U side, so it's not as bad there
            if (is_wii_u())
                set_finding(f, 3, FIND_WARN, "Priiloader is not installed",
                            "On a Wii U, only install version 0.10.0 or newer.");
            else
                set_finding(f, 3, FIND_BAD, "Priiloader is not installed",
                            "If the Wii Menu breaks, you may not get back in.");
            break;
    }
}


void share_system(void) {
    s32 region = CONF_GetRegion();
    u32 size = 0, version = 0;

    // the Wii Menu version, like 513 for 4.3U
    if (ES_GetStoredTMDSize(SM_ID, &size) >= 0 && size > 0) {
        signed_blob *blob = (signed_blob *)memalign(32, (size + 31) & ~31);
        if (blob && ES_GetStoredTMD(SM_ID, blob, size) >= 0)
            version = ((tmd *)SIGNATURE_PAYLOAD(blob))->title_version;
        free(blob);
    }

    const char *unused;
    collect_protection_info();
    share_put(is_wii_u(), 1);
    share_put(region < 0 ? 7 : region, 3);
    share_put(version, 10);
    share_put(s_has_priiloader ? 1 : s_prii_checked ? 0 : 2, 2);
    share_put(s_has_bm_ios, 1);
    share_put(get_boot2_support(&unused), 2);
}
