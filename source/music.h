// music.h
// the menu loop. plays quietly on the home screen and results.
#ifndef MUSIC_H
#define MUSIC_H

#include <stdbool.h>

// app_path is argv[0]. the on/off choice is saved next to the app.
void music_init(const char *app_path);
void music_update(bool wanted);  // once a frame, fades in or out
bool music_is_on(void);
void music_toggle(void);         // also saves the choice

#endif
