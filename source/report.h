/*
 * WiiMedic - report.h
 * Full diagnostic report generator
 */
#ifndef REPORT_H
#define REPORT_H

#include <stdbool.h>
#include "findings.h"

// Runs every check and saves the report to SD or USB
void run_report_generator(void);

// What the last run found, and what happened to the report file
const Finding *report_finding(int check);
const char    *report_saved_line(int i);  // 0 or 1
bool           report_save_failed(void);

#endif // REPORT_H
