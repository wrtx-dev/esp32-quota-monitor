#pragma once

#include <stdbool.h>
#include "usage.h"

// Starts the HTTP configuration/status server (port 80) in its own task.
void web_start(void);

// Returns true once after settings were changed from the LAN config page.
bool web_consume_config_changed(void);

// Updates the state reported by /status.
void web_set_net(bool portal_active, bool sta_connected, const char *ip);
void web_update_account(uint8_t index, const account_result_t *r);
void web_reset_accounts(void);

// Marks HTTP/portal activity (monotonic ms) and returns the last activity time.
void web_note_activity(void);
uint32_t web_last_activity_ms(void);

// Captive-portal DNS responder (answers every A query with the AP IP).
void web_dns_start(void);
void web_dns_stop(void);
