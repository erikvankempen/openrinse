// Wi-Fi setup pages (/setup) and captive portal redirects
#pragma once

#include <stdbool.h>
#include "esp_http_server.h"

// After web_start()
void portal_register(void);
// Redirects requests arriving over the setup access point to /setup; true if handled
bool portal_redirect_ap(httpd_req_t *req);
