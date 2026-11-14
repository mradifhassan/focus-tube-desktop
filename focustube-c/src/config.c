/**
 * @file config.c
 * App config & instance list.
 * Replaces config.js + instances.js (now mostly static in config.h).
 */

#include "config.h"

/* Reserved for runtime config overrides loaded from GKeyFile/settings.
 * Currently all defaults are compile-time constants in config.h. */
