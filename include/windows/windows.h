/* windows.h - the Win32 subset andoc supports, split as in the SDK:
 * winnt.h (base types), windef.h (macros), winbase.h (kernel32),
 * winuser.h (user32), wingdi.h (gdi32), winerror.h (error codes).
 * Define UNICODE before including this to select the W variants for the
 * plain names; the default is ANSI. WIN32_LEAN_AND_MEAN is accepted and has
 * no effect: the subset is already small. */
#ifndef _ANDOC_WIN_WINDOWS_H
#define _ANDOC_WIN_WINDOWS_H

#include "windef.h"
#include "winbase.h"
#include "winuser.h"
#include "wingdi.h"
#include "winerror.h"

#endif
