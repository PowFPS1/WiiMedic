/*
 * WiiMedic - controller_test.h
 * Controller diagnostics module
 */
#ifndef CONTROLLER_TEST_H
#define CONTROLLER_TEST_H

#include <gccore.h>

// Battery level as bars, 0-4
unsigned battery_raw_to_bars(u8 raw);

// Quick scan for the report (no UI output)
void scan_controllers_quick(void);

// Get controller test report as string
void get_controller_test_report(char *buf, int bufsize);

#endif // CONTROLLER_TEST_H
