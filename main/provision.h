#pragma once

#include <stdbool.h>

// Reads the "provision" data partition (written by the web flasher), validates
// it, imports the settings into NVS and erases the partition. Safe to call on
// every boot; a blank or invalid partition is ignored/cleared.
// Returns true when settings were imported successfully.
bool provision_import_and_clear(void);
