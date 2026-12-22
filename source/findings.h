// findings.h
// what each check concluded, in one plain line, for the results page
#ifndef FINDINGS_H
#define FINDINGS_H

// same order as the tiles on the home screen
typedef enum {
    CHECK_SYSTEM, CHECK_NAND, CHECK_IOS, CHECK_STORAGE, CHECK_PADS, CHECK_NET, CHECK_COUNT
} CheckId;

typedef enum {
    FIND_OK,
    FIND_NOTE,   // nothing wrong, but nothing to praise. like no controllers plugged in
    FIND_WARN,
    FIND_BAD
} FindLevel;

typedef struct {
    FindLevel level;
    char title[48];
    char detail[80];  // what to do about it, only shown for WARN and BAD
} Finding;

void set_finding(Finding *f, FindLevel level, const char *title, const char *detail);

// each check fills one in from its last run. the worst thing it found wins
void get_system_finding(Finding *f);
void get_nand_finding(Finding *f);
void get_ios_finding(Finding *f);
void get_storage_finding(Finding *f);
void get_controller_finding(Finding *f);
void get_network_finding(Finding *f);

#endif
