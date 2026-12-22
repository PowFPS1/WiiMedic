// screens.h
#ifndef SCREENS_H
#define SCREENS_H

typedef enum { LEAVE_HBC, LEAVE_MENU, LEAVE_POWER_OFF } LeaveTo;

// runs the whole interface until the user leaves
LeaveTo screens_run(void);

// can be called from an interrupt, like the power button
void screens_ask_leave(LeaveTo to);

#endif
