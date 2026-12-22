// pads.h
// the live controller test screen
#ifndef PADS_H
#define PADS_H

#include <stdbool.h>
#include "input.h"

void pads_open(void);
bool pads_draw(const Input *in);  // true when the user wants to leave
void pads_close(void);

#endif
