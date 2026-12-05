// Build number, set by tools/build.ps1 (which touches this file so it is
// recompiled every build). The self-updater compares it with the server's.
#ifndef APP_BUILD
#define APP_BUILD 0
#endif

const unsigned g_app_build = APP_BUILD;
