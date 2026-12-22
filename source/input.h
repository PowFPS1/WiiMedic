// input.h
// one set of menu controls from every Wii Remote, Classic Controller and GameCube pad
#ifndef INPUT_H
#define INPUT_H

#include <gccore.h>
#include <stdbool.h>

typedef struct {
    bool  up, down, left, right;  // repeat while held
    bool  a, b, home;             // only on the frame they're pressed
    bool  pointing;               // a Wii Remote is aimed at the screen
    bool  moved;                  // the pointer moved this frame
    float x, y;                   // pointer, in screen units
    u32   gc_pads;                // which GameCube ports answered, one bit each
} Input;

void input_init(void);
void input_poll(Input *in);

// a tiny tick on the Wii Remote that's pointing
void input_tick(void);
void input_stop_rumble(void);

#endif
