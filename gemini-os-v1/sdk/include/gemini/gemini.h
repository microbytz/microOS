#ifndef GEMINI_SDK_H
#define GEMINI_SDK_H

#define GEMINI_SDK_VERSION_MAJOR 1
#define GEMINI_SDK_VERSION_MINOR 3
#define GEMINI_SDK_VERSION ((GEMINI_SDK_VERSION_MAJOR << 16) | GEMINI_SDK_VERSION_MINOR)

// Window, drawing, events, sound, timing, files, process/system services,
// and IPv4 sockets.
#include "gemkit.h"
#include "errors.h"
#include "system.h"
#include "files.h"
#include "network.h"
#include "sockets.h"
#include "netdiag.h"
#include "appstore.h"
#include "debug.h"
#include "canvas.h"
#include "truetype.h"

#endif
