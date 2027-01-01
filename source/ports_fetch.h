/* SteamNX - a fan-made port's file downloaded on its own thread.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#ifndef STEAMNX_PORTS_FETCH_H
#define STEAMNX_PORTS_FETCH_H
#include <stddef.h>
#include "ports.h"
/* Starts downloading the port's file to nro. 0 if one is already running. */
int port_fetch_start(const struct port *p, const char *nro);
/* 0 while it runs, 1 when the checked file is in place, -1 with why. */
int port_fetch_poll(unsigned long long *done, unsigned long long *total, char *why, size_t cap);
void port_fetch_cancel(void);
#endif
