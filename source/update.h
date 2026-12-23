// update.h
// asks the Open Shop Channel which WiiMedic is the newest. it only reads the
// version from there, nothing about the Wii gets sent.
#ifndef UPDATE_H
#define UPDATE_H

// needs a working connection. gives up quietly after a few seconds
void update_check(void);

const char *update_version(void);  // like "2.1.0", or "" if there's nothing newer

#endif
