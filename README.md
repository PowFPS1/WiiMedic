<div align="center">
  <img width="128" height="48" alt="WiiMedic logo" src="https://github.com/user-attachments/assets/39cc7069-1e13-48b3-b09f-b41841d0db1d" />
</div>

<div align="center">

![Release](https://img.shields.io/github/v/release/PowFPS1/WiiMedic)
![Platform](https://img.shields.io/badge/platform-Wii%20%7C%20vWii-8a2be2)
![Homebrew Browser downloads](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2FPowFPS1%2FWiiMedic%2Fbadges%2Fhomebrew-browser.json)
![GitHub downloads](https://img.shields.io/github/downloads/PowFPS1/WiiMedic/total?label=GitHub%20downloads)

</div>

# WiiMedic

WiiMedic is a homebrew app that checks your Wii's system info, NAND, IOS versions, storage, controllers and network. It can save the results to a text file so you can share them when asking for help.

If you find it useful, a star on the repo helps a lot.

![The WiiMedic 2.0 home screen](docs/home.png)

> This is the 2.0 beta. The stable version is [1.4](https://github.com/PowFPS1/WiiMedic/releases/latest).

## Features

**Check my Wii** runs everything, then shows problems first, each with what to do about it. It also saves a report you can share.

![Results after checking a Wii](docs/results.png)

**Share** shows a QR code that opens the results on your phone, so you can send them to whoever is helping you. The results are inside the link, so nothing gets uploaded. Your WiFi name and addresses aren't in it.

![The Share screen with its QR code](docs/share.png)

You can also open one check at a time:

- **System:** firmware version, hardware revision, BootMii and Priiloader detection, and a brick protection rating
- **Wii memory:** looks for leftover files, low space, bad blocks and interrupted installs, then gives the NAND a health score out of 100
- **IOS:** lists every installed IOS, including cIOS and stubs
- **Storage:** tests how fast your SD card and USB drive are, and checks how they're formatted
- **Controllers:** a live test of buttons, sticks, rumble and batteries for Wii Remotes, Nunchuks and GameCube controllers
- **Internet:** WiFi card info, nearby networks and whether you can get online

## Requirements

- Homebrew Channel
- SD card or USB drive formatted as FAT32 (not exFAT)
- IOS58 is recommended for the best NAND/ES access, but most IOS versions work

Works on the Wii (RVL-001 and RVL-101) and Wii U vWii.

## Installation

Extract the zip to the root of your SD card or USB drive, then launch it from the Homebrew Channel. The beta has its own folder, so it won't replace 1.4.

```
/apps/WiiMedic2/
├── boot.dol
├── meta.xml
└── icon.png
```

## Controls

Works with a Wii Remote or GameCube controller.

| Button | Action |
|--------|--------|
| Wii Remote pointer, D-Pad or stick | Move around |
| A | Select |
| B | Back |
| HOME / START (GC) | Exit menu |

The controller test uses every button, so the screen tells you how to leave it. You can turn the music off on the home screen.

## Sharing a report

1. Pick Check my Wii. It saves the report when it's done.
2. Put the SD card or USB drive in your PC.
3. Open `WiiMedic_Report.txt` and paste it wherever you're getting help.

## Building from source

You need [devkitPro](https://devkitpro.org/) with devkitPPC, libogc 3.0.0+ and libfat.

```bash
export DEVKITPPC=/opt/devkitpro/devkitPPC
make
```

To build a release zip:

```bash
make dist
```

## Credits

Made by **PowFPS1**.

**Abdelali221** helped with the WiFi card info and AP scanning.

The font is [M PLUS Rounded 1c](https://fonts.google.com/specimen/M+PLUS+Rounded+1c), under the Open Font License (see `licenses`).

Built with [devkitPro](https://devkitpro.org/) and [libogc](https://github.com/devkitPro/libogc). Thanks to r/WiiHacks and GBAtemp for feedback and testing.

## Changelog

### v2.0.0 beta 2
- **Share:** a QR code after Check my Wii opens your results on your phone, and the report has the same link
- Knows when it's on a Wii U, and gives the right advice there for Priiloader, cIOS and internet
- Fixed IOS notes running under the scroll bar on 4:3 TVs
- Nearby WiFi networks line up in columns
- The report no longer includes the Device ID, a number unique to each Wii
- Keeping your old report is now the first choice
- Tells you when a drive is exFAT, NTFS, WBFS or GPT, instead of saying nothing is plugged in
- Finds a drive you plug in after WiiMedic has started
- Storage tips only show when they fit your drives
- Says when a newer WiiMedic is out, if your Wii is online. The page you open with Share does too
- The report only shows the first half of your Wii's local IP address
- New icon

### v2.0.0 beta 1
- New look, with pointer controls, sounds and menu music
- Check my Wii runs everything and lists problems first, each with what to do about it
- New live controller test for buttons, sticks, rumble and batteries
- The checks still run if there's nowhere to save a report
- Works in 4:3 and 16:9

### v1.4.0
- Fixed NAND used and free space being swapped, which made healthy Wiis score badly. If an older version gave you a low score, run it again
- NAND check now shows the real number of bad blocks
- Fixed the brick rating saying GOOD when nothing could rescue the Wii. It now only counts Priiloader, and says NOT SURE when it can't tell
- Reports now run every check for you. IOS and storage used to say "Not run yet" unless you opened them first
- Reports no longer include WiFi network names, network addresses or your Wii's MAC address. These could show where you live if you posted a report online
- Reports now include storage speeds, storage errors, sticks, batteries and extensions
- Fixed a possible crash from two loading spinners running at once during a report
- WiiMedic now tells you if the report didn't save properly
- cIOS in slot 248 is now detected
- IOS scan now recognizes Nintendo's stubs, like IOS60 v6400, instead of calling them OK. The list is sorted too
- Network test no longer says the WiFi module is working when it isn't responding
- Fixed the WiFi card info showing random values when the Wii couldn't read it, and the channel list being off by one
- The speed test no longer calls a drive slow because of one bad run
- Fixed GameCube controllers sometimes showing as "Nothing here"
- A failed NAND check no longer shows as 100/100 in the report

### v1.3.2
- Fixed the AP scan showing garbled SSIDs and BSSIDs on some IOS versions (`bss->length` is in 2-byte units but was used as bytes)
- Fixed an infinite hang if the WiFi thread failed to start
- NAND health score now shows N/A when space data can't be read, instead of a false 100/100
- Output over 256 lines now shows a warning that it was cut off

<details>
<summary>Older versions</summary>

### v1.3.1
- Added the loading spinner to every diagnostic screen
- Fixed exiting to the Homebrew Channel on v1.0.8+ installs. It now tries `LULZ`, `OHBC` (vWii), `JODI`, `HAXX`, then the System Menu
- Fixed NAND used and free space being swapped, which also made the health score and bar graphs wrong
- Fixed a double slash in the path for numbered reports, which some FAT implementations reject
- Fixed the brick rating being different on screen and in the report
- Added a note that SD cards over 32GB need to be FAT32, not exFAT
- Removed dead code in `is_known_stub_revision()`
- Moved the duplicated IP config and connection test code into one helper

### v1.3.0
- Added a loading animation to report generation
- Fixed GameCube controllers showing as not detected when idle
- Exiting now falls back to the System Menu if the Homebrew Channel isn't found
- IOS revision 65280 is now detected as a Nintendo stub
- Fixed the IOS236 label. It's a cIOS installer slot, not BootMii IOS
- Storage benchmark now stops cleanly if storage fails mid-test
- Replaced `sprintf` with `snprintf` in the network code
- Reports reuse the NAND scan if you already ran it
- Priiloader info is now cached
- Made an 8KB stack buffer in the report generator static

### v1.2.0
- Added Priiloader version detection
- Moved network setup to its own thread so the UI doesn't freeze
- Battery now shows 0-4 bars like the Wii Menu (still not perfect)
- Fixed reports getting cut off when WiFi hardware data is missing or corrupt
- Added the `s_wdinfo_valid` flag for corrupt WiFi hardware info
- Improved stick drift detection for GameCube and Wii extension controllers
- Report headers are now patched with `memcpy`

### v1.1.0
- Added the brick protection check (Priiloader, BootMii/boot2, BootMii/IOS)
- Added WiFi card info: MAC address, firmware version, country code and channels
- Added the AP scanner: SSID, signal strength, channel and security type
- Added scrolling to diagnostic screens (up/down by line, left/right by page)
- Fixed Wii Remote detection
- Saving a report now asks whether to replace an existing one, keep both or cancel
- Reports save to USB if there's no SD card
- All module output now goes through the scroll buffer

### v1.0.0
- Initial release

</details>
