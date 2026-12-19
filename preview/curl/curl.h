/* Desktop preview only. */
#pragma once
#define CURL_GLOBAL_DEFAULT 3
static inline int curl_global_init(long f) { (void)f; return 0; }
static inline void curl_global_cleanup(void) {}
