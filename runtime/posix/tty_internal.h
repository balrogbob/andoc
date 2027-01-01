/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* tty_internal.h - shared by tty_core.c and tty_pty.c only. */
#ifndef _ANDOC_TTY_INTERNAL_H
#define _ANDOC_TTY_INTERNAL_H

#include <termios.h>
#include <sys/ioctl.h>
#include "px_internal.h"

/* the state of a terminal that is not a console (a pty) */
typedef struct px_tty_state {
  struct termios t;
  struct winsize ws;
  pid_t pgrp;
} px_tty_state;

void __px_tty_default_termios(struct termios *t);
/* the state kept for a pty master or slave description, else NULL */
px_tty_state *__px_pty_state(px_file *f);
/* ioctls that only ptys have (TIOCGPTN ...) and the resize of the pseudo
 * console; -2 when not handled */
int __px_pty_ioctl(px_file *f, unsigned long req, void *arg);
/* number of bytes waiting in a pty master (FIONREAD) */
int __px_pty_master_avail(px_file *f);
int __px_pty_name(px_file *f, char *buf, size_t len);

/* Win32 pieces not in px_win32.h */
typedef struct {
  WORD type;
  WORD pad_;
  union {
    struct {
      DWORD down;
      WORD repeat, vk, scan, ch;
      DWORD ctl;
    } key;
    struct {
      SHORT x, y;
    } size;
    DWORD raw[4];
  } ev;
} PX_INPUT_RECORD;
#define PX_KEY_EVENT 1
#define PX_WINDOW_BUFFER_SIZE_EVENT 4

BOOL ReadConsoleInputW(HANDLE h, PX_INPUT_RECORD *buf, DWORD n, LPDWORD got);
BOOL PeekConsoleInputW(HANDLE h, PX_INPUT_RECORD *buf, DWORD n, LPDWORD got);
BOOL GetNumberOfConsoleInputEvents(HANDLE h, LPDWORD n);
BOOL FlushConsoleInputBuffer(HANDLE h);

#endif
