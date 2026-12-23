// qr.h
// turns a link into a QR code
#ifndef QR_H
#define QR_H

#include <gctypes.h>
#include <stdbool.h>

#define QR_MAX_SIZE 41

typedef struct {
    int size;                              // squares along one side
    u8  dark[QR_MAX_SIZE][QR_MAX_SIZE];    // [y][x], 1 = black
} QrCode;

// text can be anything. code can only use 0-9 and A-Z, which take up less room.
// false if it doesn't fit.
bool qr_make(QrCode *qr, const char *text, const char *code);

#endif
