#ifndef KINTSUGI_SDK_H
#define KINTSUGI_SDK_H

/* KintsugiOS userspace SDK umbrella header.
 *
 * One include gives an application every stable ABI and the portable helpers:
 *   - POSIX-shaped process/IO wrappers (posix.h, runtime.h)
 *   - Filesystem, environment, auth and error tables
 *   - Desktop, graphics, GUI-window and TUI ABIs
 *   - Shared signal numbers
 *
 * Applications should not include kernel headers or poke hardware ports.
 * New kernel features are exposed as syscalls in the ABI headers below. */
#include "../shared/signal.h"
#include "authabi.h"
#include "desktopabi.h"
#include "envabi.h"
#include "errors.h"
#include "fsabi.h"
#include "gfx.h"
#include "ioabi.h"
#include "posix.h"
#include "runtime.h"
#include "shellabi.h"
#include "sysabi.h"
#include "tuiabi.h"

#endif
