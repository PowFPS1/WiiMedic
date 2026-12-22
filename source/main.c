#include <fat.h>
#include <gccore.h>
#include <ogc/system.h>
#include <wiiuse/wpad.h>

#include "gfx.h"
#include "input.h"
#include "music.h"
#include "screens.h"
#include "sound.h"


static void on_power(void)               { screens_ask_leave(LEAVE_POWER_OFF); }
static void on_remote_power(s32 chan)    { (void)chan; screens_ask_leave(LEAVE_POWER_OFF); }
static void on_reset(u32 irq, void *ctx) { (void)irq; (void)ctx; screens_ask_leave(LEAVE_MENU); }


int main(int argc, char **argv) {
    gfx_init();
    input_init();
    sound_init();
    fatInitDefault();
    music_init(argc > 0 ? argv[0] : NULL);

    SYS_SetPowerCallback(on_power);
    SYS_SetResetCallback(on_reset);
    WPAD_SetPowerButtonCallback(on_remote_power);

    LeaveTo to = screens_run();

    gfx_black();
    sound_end();
    WPAD_Shutdown();

    if (to == LEAVE_POWER_OFF) SYS_ResetSystem(SYS_POWEROFF, 0, 0);

    if (to == LEAVE_HBC) {
        // try HBC title IDs newest to oldest. LULZ is what HackMii installs these days.
        // OHBC is the vWii variant. JODI and HAXX are ancient but whatever,
        // fall back to system menu if none of them are installed.
        if (WII_LaunchTitle(0x000100014C554C5AULL) < 0)   // LULZ - modern
          if (WII_LaunchTitle(0x000100014F484243ULL) < 0)  // OHBC - vWii
            if (WII_LaunchTitle(0x000100014A4F4449ULL) < 0) // JODI - old
              WII_LaunchTitle(0x0001000148415858ULL);       // HAXX - ancient
    }
    SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
    return 0;
}
