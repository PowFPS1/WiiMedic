// share.h
// puts the results in a link, so there's nothing to upload. the page it opens
// is docs/index.html, and it reads everything back out of the link.
#ifndef SHARE_H
#define SHARE_H

#include <gctypes.h>
#include "qr.h"

// call after every check has run
void share_make(void);

const char   *share_link(void);  // "" if there isn't one
const QrCode *share_qr(void);

// adds a number to the link using this many bits. too big becomes the biggest
void share_put(u32 value, int bits);

// each check adds its own facts, in this order. docs/index.html reads them back
// the same way, so change both, and raise SHARE_FORMAT so old links still work
void share_system(void);
void share_nand(void);
void share_ios(void);
void share_storage(void);
void share_controllers(void);
void share_network(void);

#endif
