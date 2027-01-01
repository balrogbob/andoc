/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_internal.h - BX ("Balrog X"), the built-in X11 server of the POSIX layer.
 *
 * A program that connects to the X display socket /tmp/.X11-unix/X<n> (or the
 * abstract name of it) while nothing is bound there gets a connection to an
 * X server running inside the same process, on one BX thread, which shows
 * every top-level X window as a Win32 window. See docs/BX.md.
 *
 * Files:
 *   bx_chan.c    the in-process transport (a socket-like fd kind), the
 *                connect hook and the startup constructor
 *   bx_server.c  the BX thread, clients, connection setup, request dispatch,
 *                replies, errors and events, resource ids
 *   bx_atom.c    atoms, properties, selections, colours and colormaps,
 *                cursors, extensions and the small requests
 *   bx_font.c    core fonts from the installed Windows fonts, XLFD names
 *   bx_window.c  the window tree, configuration, mapping, exposures, event
 *                selection and propagation, grabs, focus
 *   bx_clip.c    the clipboard bridge, XDND from Windows; bx_image.c: PNG
 *   bx_share.c   ANDOC_BX=shared: other processes on this server
 *   bx_desk.c    fonts' DPI, antialiasing, cursor size as X resources
 *   bx_wm.c      the window manager: styles, states, hints, client messages
 *   bx_draw.c    GCs, pixmaps, clipping and all drawing, images
 *   bx_host.c    the Win32 side: top-level windows, painting, input,
 *                keyboard mapping, cursors, the clipboard bridge
 *   bx_ext.c     the extension registry and the smallest extensions; the
 *                others have a file each (bx_shm.c, bx_render.c, ...)
 *
 * Everything below the transport runs on the BX thread only, so the server
 * needs no locks; the transport is the only shared state. */
#ifndef _ANDOC_BX_INTERNAL_H
#define _ANDOC_BX_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include "px_internal.h"
#include "bx_win32.h"

/* ---- protocol constants ---- */

enum {
  BX_Success = 0, BX_BadRequest = 1, BX_BadValue, BX_BadWindow, BX_BadPixmap, BX_BadAtom,
  BX_BadCursor, BX_BadFont, BX_BadMatch, BX_BadDrawable, BX_BadAccess, BX_BadAlloc, BX_BadColor,
  BX_BadGC, BX_BadIDChoice, BX_BadName, BX_BadLength, BX_BadImplementation
};

enum {
  BX_KeyPress = 2, BX_KeyRelease, BX_ButtonPress, BX_ButtonRelease, BX_MotionNotify, BX_EnterNotify,
  BX_LeaveNotify, BX_FocusIn, BX_FocusOut, BX_KeymapNotify, BX_Expose, BX_GraphicsExpose, BX_NoExpose,
  BX_VisibilityNotify, BX_CreateNotify, BX_DestroyNotify, BX_UnmapNotify, BX_MapNotify, BX_MapRequest,
  BX_ReparentNotify, BX_ConfigureNotify, BX_ConfigureRequest, BX_GravityNotify, BX_ResizeRequest,
  BX_CirculateNotify, BX_CirculateRequest, BX_PropertyNotify, BX_SelectionClear, BX_SelectionRequest,
  BX_SelectionNotify, BX_ColormapNotify, BX_ClientMessage, BX_MappingNotify, BX_GenericEvent
};

#define BX_KeyPressMask (1u << 0)
#define BX_KeyReleaseMask (1u << 1)
#define BX_ButtonPressMask (1u << 2)
#define BX_ButtonReleaseMask (1u << 3)
#define BX_EnterWindowMask (1u << 4)
#define BX_LeaveWindowMask (1u << 5)
#define BX_PointerMotionMask (1u << 6)
#define BX_PointerMotionHintMask (1u << 7)
#define BX_Button1MotionMask (1u << 8)
#define BX_Button2MotionMask (1u << 9)
#define BX_Button3MotionMask (1u << 10)
#define BX_Button4MotionMask (1u << 11)
#define BX_Button5MotionMask (1u << 12)
#define BX_ButtonMotionMask (1u << 13)
#define BX_KeymapStateMask (1u << 14)
#define BX_ExposureMask (1u << 15)
#define BX_VisibilityChangeMask (1u << 16)
#define BX_StructureNotifyMask (1u << 17)
#define BX_ResizeRedirectMask (1u << 18)
#define BX_SubstructureNotifyMask (1u << 19)
#define BX_SubstructureRedirectMask (1u << 20)
#define BX_FocusChangeMask (1u << 21)
#define BX_PropertyChangeMask (1u << 22)
#define BX_ColormapChangeMask (1u << 23)
#define BX_OwnerGrabButtonMask (1u << 24)
#define BX_AllEventMask 0x01FFFFFFu
#define BX_DeviceEventMask 0x0000607Fu   /* legal in do-not-propagate */

/* key/button state bits */
#define BX_ShiftMask (1u << 0)
#define BX_LockMask (1u << 1)
#define BX_ControlMask (1u << 2)
#define BX_Mod1Mask (1u << 3)
#define BX_Mod2Mask (1u << 4)
#define BX_Mod3Mask (1u << 5)
#define BX_Mod4Mask (1u << 6)
#define BX_Mod5Mask (1u << 7)
#define BX_Button1Mask (1u << 8)

/* predefined atoms used by the server itself */
enum {
  BX_ATOM_PRIMARY = 1, BX_ATOM_SECONDARY = 2, BX_ATOM_ATOM = 4, BX_ATOM_CARDINAL = 6,
  BX_ATOM_INTEGER = 19, BX_ATOM_RESOURCE_MANAGER = 23, BX_ATOM_STRING = 31, BX_ATOM_WINDOW = 33, BX_ATOM_WM_HINTS = 35,
  BX_ATOM_WM_CLASS = 67, BX_ATOM_WM_ICON_NAME = 37, BX_ATOM_WM_NAME = 39,
  BX_ATOM_WM_NORMAL_HINTS = 40, BX_ATOM_WM_SIZE_HINTS = 41, BX_ATOM_WM_TRANSIENT_FOR = 68,
  BX_ATOM_LAST_PREDEFINED = 68
};

/* ---- the transport (bx_chan.c) ---- */

typedef struct bx_chan bx_chan;
/* A new connection: the client end is installed as an fd (returned in
 * *client_fd); the server end is returned. NULL with errno on failure. */
bx_chan *__bx_chan_new(int *client_fd);
/* Moves everything the client wrote into the server's work buffer
 * (*buf/*len/*cap, appended). Returns 1 if bytes were moved, 0 if none; sets
 * *client_gone once the client closed its end. */
int __bx_chan_take(bx_chan *ch, unsigned char **buf, size_t *len, size_t *cap, int *client_gone);
/* Queues output for the client; -1 if the client is not reading (backlog
 * too large) or is gone. */
int __bx_chan_put(bx_chan *ch, const void *p, size_t n);
/* The server is done with the connection: the client sees end of file. */
void __bx_chan_close(bx_chan *ch);
void __bx_chan_hangup(bx_chan *ch);
/* bx_share.c */
int __bx_share_connect(const char *path, int display);
int __bx_share_join(const char *path);
/* Bytes queued for the client and not yet read. */
size_t __bx_chan_backlog(bx_chan *ch);
/* Waits on the server's wake event, used by the clients' ends. */
extern HANDLE __bx_wake;

/* ---- resources ---- */

enum {
  BX_RES_WINDOW = 1, BX_RES_PIXMAP, BX_RES_GC, BX_RES_FONT, BX_RES_CURSOR, BX_RES_COLORMAP,
  /* the extensions' resources: each starts with a bx_xres */
  BX_RES_EXT = 32, BX_RES_SHMSEG = BX_RES_EXT, BX_RES_PICTURE, BX_RES_GLYPHSET, BX_RES_REGION,
  BX_RES_DAMAGE, BX_RES_COUNTER, BX_RES_ALARM, BX_RES_FENCE
};

typedef struct bx_client bx_client;

typedef struct bx_res {
  uint32_t id;
  uint8_t type;
  bx_client *owner;   /* NULL: the server's */
} bx_res;

typedef struct bx_drawable {
  bx_res r;
  uint8_t depth;
  uint8_t is_window;
  int width, height;
} bx_drawable;

typedef struct bx_pixmap {
  bx_drawable d;
  int refs;           /* the id (until FreePixmap) and every user (GC tile, background) */
  uint32_t *px;       /* width*height pixels, one uint32 each whatever the depth */
  void *shared;       /* px is in this MIT-SHM segment (bits above the depth are the client's) */
  void (*release)(struct bx_pixmap *p);
} bx_pixmap;

typedef struct bx_evsel {
  struct bx_evsel *next;
  bx_client *c;
  uint32_t mask;
} bx_evsel;

typedef struct bx_prop {
  struct bx_prop *next;
  uint32_t name, type;
  uint8_t format;
  uint32_t nbytes;
  unsigned char *data;   /* 16/32-bit data in host (little-endian) order */
} bx_prop;

typedef struct bx_cursor {
  bx_res r;
  int refs;
  int shape;         /* glyph index of the cursor font, or -1 for a pixmap cursor */
  HCURSOR hc;        /* system cursor or created cursor */
  int owned;         /* hc was created (DestroyCursor) */
  uint32_t *argb;    /* RENDER cursors: the premultiplied image */
  int w, h, hx, hy;
  int nframes;       /* > 0: animated; hc is that of the frame shown */
  struct bx_cursor **frames;
  uint32_t *delays;  /* ms */
  uint32_t serial, name;   /* XFIXES: a number set when first shown, an atom */
} bx_cursor;

struct bx_host;

typedef struct bx_window {
  bx_drawable d;
  struct bx_window *parent;
  struct bx_window *first, *last;   /* children, bottom to top */
  struct bx_window *prev, *next;    /* siblings: prev is below, next above */
  int x, y, bw;                     /* relative to the parent's origin */
  uint16_t cls;                     /* 1 InputOutput, 2 InputOnly */
  uint32_t visual;
  uint8_t mapped, override_redirect, bit_gravity, win_gravity, backing_store, save_under;
  uint8_t bg_mode;                  /* 0 None, 1 pixel, 2 pixmap, 3 ParentRelative */
  uint8_t border_mode;              /* 1 pixel, 2 pixmap */
  uint8_t destroyed;
  uint32_t bg_pixel, border_pixel;
  bx_pixmap *bg_pixmap, *border_pixmap;
  uint32_t backing_planes, backing_pixel, colormap, dont_propagate;
  bx_cursor *cursor;
  bx_evsel *sel;
  bx_prop *props;
  struct bx_host *host;             /* top-levels (children of the root) only */
  struct bx_picture *pictures;      /* RENDER pictures on this window (bx_render.c) */
  struct bx_shape *shape;           /* NULL: never shaped (bx_shape.c) */
} bx_window;

typedef struct bx_rect {
  int x1, y1, x2, y2;               /* half-open */
} bx_rect;

typedef struct bx_region {
  bx_rect *r;
  int n, cap;
} bx_region;

enum { BX_SHAPE_BOUNDING, BX_SHAPE_CLIP, BX_SHAPE_INPUT };
typedef struct bx_shape {
  uint8_t set[3];
  bx_region g[3];                   /* interior coordinates, canonical */
  bx_evsel *sel;                    /* ShapeNotify wanted */
} bx_shape;

typedef struct bx_gc {
  bx_res r;
  uint8_t depth;
  uint8_t function, line_style, cap_style, join_style, fill_style, fill_rule, arc_mode;
  uint8_t subwindow_mode, graphics_exposures, dash_offset_set;
  uint32_t plane_mask, fg, bg;
  uint16_t line_width;
  bx_pixmap *tile, *stipple;
  int ts_x, ts_y;
  struct bx_font *font;             /* counted; NULL: the default font */
  int clip_x, clip_y;
  bx_pixmap *clip_mask;
  bx_rect *clip_rects;              /* NULL with nclip < 0: no clip rectangles */
  int nclip;
  uint16_t dash_offset;
  uint8_t *dashes;
  int ndashes;
} bx_gc;

typedef struct bx_colormap {
  bx_res r;
  uint32_t visual;
  uint32_t window;
  int installed;
} bx_colormap;

typedef struct bx_font {
  bx_res r;
  int refs;           /* the id (until CloseFont) and every GC using it */
  int is_cursor_font;
  struct bx_face *face;   /* NULL for the cursor font */
  char *name;             /* the full XLFD */
} bx_font;

/* ---- clients (bx_server.c) ---- */

#define BX_MAX_CLIENTS 256
#define BX_CLIENT_SHIFT 21
#define BX_CLIENT_MASK 0x001FFFFFu

struct bx_client {
  int index;
  uint32_t base, mask;
  int swap;                 /* the client is MSBFirst: swap 16/32-bit fields */
  int state;                /* 0 awaiting setup, 1 running, 2 closing */
  int big;                  /* BIG-REQUESTS enabled */
  uint32_t seq;             /* sequence number of the request being processed */
  int closedown;            /* 0 Destroy, 1 RetainPermanent, 2 RetainTemporary */
  bx_chan *ch;
  unsigned char *in;        /* bytes received, not yet processed */
  size_t inlen, incap;
  unsigned char *out;       /* output assembled during one pass */
  size_t outlen, outcap;
  int gone;
  int nres;                 /* resources owned */
  int xcmisc_next;          /* XC-MISC GetXIDRange cursor */
  int waiting;              /* blocked by SYNC's Await: its requests wait */
};

/* the server state */
typedef struct bx_server {
  HANDLE thread;
  DWORD tid;
  int started;
  volatile long stopping;
  SRWLOCK newlock;
  bx_chan *pending[64];
  int npending;
  bx_client *clients[BX_MAX_CLIENTS];
  int nclients;
  int grab_client;          /* GrabServer holder index, 0 = none */
  /* the screen */
  int sw, sh, mmw, mmh;     /* size in pixels and millimetres */
  int vx, vy;               /* origin of the virtual desktop in Windows screen coordinates */
  bx_window *root;
  uint32_t root_visual, argb_visual, default_cmap;
  /* input state */
  uint32_t focus;           /* window id, 0 None, 1 PointerRoot */
  uint8_t focus_revert;
  uint32_t focus_time;
  bx_window *pointer_win;   /* deepest window under the pointer (BX windows only) */
  int ptr_x, ptr_y;         /* root coordinates */
  uint16_t buttons;         /* Button1Mask.. bits currently down */
  /* active pointer grab */
  bx_client *pgrab_client;
  bx_window *pgrab_win;
  uint32_t pgrab_mask;
  int pgrab_owner_events, pgrab_implicit;
  bx_window *pgrab_confine;
  bx_cursor *pgrab_cursor;
  bx_client *kgrab_client;
  bx_window *kgrab_win;
  int kgrab_owner_events;
  /* keyboard */
  uint8_t keys_down[32];
  /* last time stamp handed out */
  uint32_t last_time;
} bx_server;

extern bx_server __bx;

/* ---- requests ---- */

/* A request being processed: data points at the request's first byte. */
typedef struct bx_req {
  bx_client *c;
  const unsigned char *p;
  size_t len;          /* bytes, header included */
  size_t hdr;          /* 4, or 8 with a BIG-REQUESTS length */
  uint8_t op, data;
} bx_req;

static inline uint16_t bx_rd16(const bx_client *c, const unsigned char *p) {
  return c->swap ? (uint16_t)(p[0] << 8 | p[1]) : (uint16_t)(p[0] | p[1] << 8);
}
static inline uint32_t bx_rd32(const bx_client *c, const unsigned char *p) {
  return c->swap ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]
                 : (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline void bx_wr16(const bx_client *c, unsigned char *p, uint32_t v) {
  if (c->swap) {
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
  } else {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
  }
}
static inline void bx_wr32(const bx_client *c, unsigned char *p, uint32_t v) {
  if (c->swap) {
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
  } else {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
  }
}
/* little-endian host access */
static inline uint32_t bx_le32(const unsigned char *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline void bx_put32le(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)v;
  p[1] = (unsigned char)(v >> 8);
  p[2] = (unsigned char)(v >> 16);
  p[3] = (unsigned char)(v >> 24);
}

#define R8(r, off) ((r)->p[off])
#define R16(r, off) bx_rd16((r)->c, (r)->p + (off))
#define R32(r, off) bx_rd32((r)->c, (r)->p + (off))

/* Request handler: returns 0 or an error code; *bad gets the bad value. */
typedef int (*bx_handler)(bx_req *r, uint32_t *bad);

/* ---- bx_server.c ---- */
void __bx_start(void);
void __bx_server_connect(bx_chan *ch);
uint32_t __bx_time(void);
/* resource table */
void *__bx_lookup(uint32_t id, int type);       /* NULL if missing or of another type */
bx_res *__bx_lookup_any(uint32_t id);
int __bx_add(bx_res *r);                         /* 0, or -1 (out of memory) */
void __bx_remove(uint32_t id);
void __bx_each_resource(void (*fn)(bx_res *r, void *arg), void *arg);   /* fn must not add or remove any */
int __bx_id_ok(bx_client *c, uint32_t id);       /* a fresh id in the client's range */
void __bx_free_client_resources(bx_client *c);
/* output: a reply of 32 bytes plus extra (extra padded by the caller to 4) */
unsigned char *__bx_reply(bx_client *c, size_t extra);   /* header pre-filled: type 1, seq, length */
void __bx_send(bx_client *c, const void *p, size_t n);
void __bx_error(bx_client *c, int code, uint32_t bad, uint8_t major, uint16_t minor);
/* events: ev is a 32-byte event in host order; it is swapped and given the
 * client's sequence number */
void __bx_event(bx_client *c, const unsigned char *ev);
void __bx_swap_event(unsigned char *ev);
void __bx_kill_client(bx_client *c);
void __bx_flush_all(void);
/* Runs the dispatcher for every client with input. */
void __bx_serve(void);

/* ---- bx_atom.c ---- */
void __bx_atoms_init(void);
uint32_t __bx_atom(const char *name, int len, int only_if_exists);   /* 0 if missing / out of memory */
const char *__bx_atom_name(uint32_t a, int *len);                    /* NULL if no such atom */
int __bx_atom_valid(uint32_t a);
bx_prop *__bx_prop_find(bx_window *w, uint32_t name);
void __bx_props_free(bx_window *w);
/* Replaces a property as ChangeProperty Replace from the server itself. */
int __bx_prop_set(bx_window *w, uint32_t name, uint32_t type, int format, const void *data, uint32_t nitems,
                  int notify);
void __bx_prop_delete(bx_window *w, uint32_t name);
void __bx_selection_own(uint32_t atom, uint32_t win);
void __bx_selection_window_gone(bx_window *w);
void __bx_selection_client_gone(bx_client *c);
void __bx_selection_lost(uint32_t atom);   /* the clipboard bridge lost it to Windows */
int __bx_named_color(const char *name, int len, uint16_t rgb[3]);
void __bx_cursor_unref(bx_cursor *cu);
/* request handlers */
int __bx_InternAtom(bx_req *r, uint32_t *bad);
int __bx_GetAtomName(bx_req *r, uint32_t *bad);
int __bx_ChangeProperty(bx_req *r, uint32_t *bad);
int __bx_DeleteProperty(bx_req *r, uint32_t *bad);
int __bx_GetProperty(bx_req *r, uint32_t *bad);
int __bx_ListProperties(bx_req *r, uint32_t *bad);
int __bx_RotateProperties(bx_req *r, uint32_t *bad);
int __bx_SetSelectionOwner(bx_req *r, uint32_t *bad);
int __bx_GetSelectionOwner(bx_req *r, uint32_t *bad);
int __bx_ConvertSelection(bx_req *r, uint32_t *bad);
int __bx_CreateColormap(bx_req *r, uint32_t *bad);
int __bx_FreeColormap(bx_req *r, uint32_t *bad);
int __bx_CopyColormapAndFree(bx_req *r, uint32_t *bad);
int __bx_InstallColormap(bx_req *r, uint32_t *bad);
int __bx_UninstallColormap(bx_req *r, uint32_t *bad);
int __bx_ListInstalledColormaps(bx_req *r, uint32_t *bad);
int __bx_AllocColor(bx_req *r, uint32_t *bad);
int __bx_AllocNamedColor(bx_req *r, uint32_t *bad);
int __bx_AllocColorCells(bx_req *r, uint32_t *bad);
int __bx_AllocColorPlanes(bx_req *r, uint32_t *bad);
int __bx_FreeColors(bx_req *r, uint32_t *bad);
int __bx_StoreColors(bx_req *r, uint32_t *bad);
int __bx_StoreNamedColor(bx_req *r, uint32_t *bad);
int __bx_QueryColors(bx_req *r, uint32_t *bad);
int __bx_LookupColor(bx_req *r, uint32_t *bad);
int __bx_CreateCursor(bx_req *r, uint32_t *bad);
int __bx_CreateGlyphCursor(bx_req *r, uint32_t *bad);
int __bx_FreeCursor(bx_req *r, uint32_t *bad);
int __bx_RecolorCursor(bx_req *r, uint32_t *bad);
int __bx_QueryBestSize(bx_req *r, uint32_t *bad);

/* ---- extensions (bx_ext.c) ---- */
typedef struct bx_ext {
  const char *name;
  uint8_t major;                      /* 128-255 */
  uint8_t first_event, nevents;       /* 64-127, 0 = no events */
  uint8_t first_error;                /* 128-255, 0 = no errors */
  bx_handler dispatch;                /* every request; r->data is the minor opcode */
  void (*client_gone)(bx_client *c);  /* before its resources are freed */
  void (*window_gone)(bx_window *w);
  const char *const *ev_layout;       /* per event: field widths, as ev_layout in bx_server.c */
  const char *(*layout_of)(const unsigned char *ev);   /* instead, if one code has events of several forms */
} bx_ext;
/* the common start of the extensions' resources (type >= BX_RES_EXT) */
typedef struct bx_xres {
  bx_res r;
  void (*destroy)(struct bx_xres *x);   /* the id is already gone from the table */
} bx_xres;
int __bx_xres_add(bx_client *c, bx_xres *x, uint32_t id, int type, void (*destroy)(bx_xres *));   /* 0 or -1 */
void __bx_xres_free(bx_xres *x);       /* removes the id and calls destroy */
extern const bx_ext __bx_ext_shm;      /* bx_shm.c */
extern const bx_ext __bx_ext_render;   /* bx_render.c */
extern const bx_ext __bx_ext_xfixes;   /* bx_xfixes.c */
extern const bx_ext __bx_ext_damage;   /* bx_damage.c */
extern const bx_ext __bx_ext_shape;    /* bx_shape.c */
extern const bx_ext __bx_ext_xkb;      /* bx_xkb.c */
extern const bx_ext __bx_ext_randr, __bx_ext_xinerama;   /* bx_randr.c */
extern const bx_ext __bx_ext_sync;     /* bx_sync.c */
void __bx_randr_changed(void);         /* the monitors may have changed */
int __bx_QueryExtension(bx_req *r, uint32_t *bad);
int __bx_ListExtensions(bx_req *r, uint32_t *bad);
int __bx_Extension(bx_req *r, uint32_t *bad);   /* major opcodes >= 128 */
const char *__bx_ext_event_layout(const unsigned char *ev);   /* NULL if no extension has this event */
void __bx_ext_client_gone(bx_client *c);
void __bx_ext_window_gone(bx_window *w);

/* ---- bx_font.c ---- */
#define BX_CURSOR_GLYPHS 154
/* one rasterised character: its ink is rsb-lsb wide and ascent+descent high
 * (bits: rows of stride bytes, the leftmost pixel in the high bit) */
typedef struct bx_glyph {
  int16_t lsb, rsb, width, ascent, descent;
  uint8_t loaded, exists;
  int stride;
  uint8_t *bits;
} bx_glyph;
static inline int __bx_glyph_bit(const bx_glyph *g, int x, int y) {
  return x >= 0 && y >= 0 && x < g->rsb - g->lsb && y < g->ascent + g->descent &&
         (g->bits[y * g->stride + (x >> 3)] >> (7 - (x & 7)) & 1);
}
const bx_glyph *__bx_face_glyph(struct bx_face *f, unsigned code);   /* NULL: no such character */
const bx_glyph *__bx_font_glyph(bx_font *f, unsigned code);          /* the default character instead */
void __bx_font_extents(bx_font *f, int *ascent, int *descent);
bx_font *__bx_font_default(void);
void __bx_font_unref(bx_font *f);
int __bx_OpenFont(bx_req *r, uint32_t *bad);
int __bx_CloseFont(bx_req *r, uint32_t *bad);
int __bx_QueryFont(bx_req *r, uint32_t *bad);
int __bx_QueryTextExtents(bx_req *r, uint32_t *bad);
int __bx_ListFonts(bx_req *r, uint32_t *bad);
int __bx_ListFontsWithInfo(bx_req *r, uint32_t *bad);
int __bx_SetFontPath(bx_req *r, uint32_t *bad);
int __bx_GetFontPath(bx_req *r, uint32_t *bad);

/* ---- regions (bx_window.c): lists of rectangles; canonical form is the
 * y-x banded one (bands top to bottom, rectangles left to right, maximal
 * horizontally, identical adjacent bands merged), as the sample server's
 * regions, so exposure rectangles come out in the same order ---- */
void __bx_region_init(bx_region *g);
void __bx_region_free(bx_region *g);
int __bx_region_add(bx_region *g, const bx_rect *r);       /* appends (no merge) */
void __bx_region_subtract(bx_region *g, const bx_rect *r);
void __bx_region_intersect(bx_region *g, const bx_rect *r);
void __bx_region_intersect_region(bx_region *g, const bx_region *h);
void __bx_region_translate(bx_region *g, int dx, int dy);
void __bx_region_canon(bx_region *g);
bx_rect __bx_region_extents(const bx_region *g);   /* all 0 when empty */

/* ---- bx_shape.c ---- */
int __bx_shape_get(const bx_window *w, int kind, bx_region *out);   /* the default without one; 0 or -1 */
int __bx_shape_set(bx_window *w, int kind, bx_region *g);   /* g is taken over, NULL: none; 0 or an error */
int __bx_shape_contains(const bx_window *w, int kind, int x, int y);

/* ---- bx_damage.c ---- */
extern int __bx_ndamage;                                       /* call the next three only when not 0 */
void __bx_damage_host(bx_window *top, const bx_rect *r);       /* r of a backing store was drawn */
void __bx_damage_pixmap(bx_drawable *d, const bx_rect *r);
void __bx_damage_drawable_gone(bx_drawable *d);

/* ---- bx_xfixes.c ---- */
bx_region *__bx_xfixes_region(uint32_t id, uint32_t *bad, int *err);
/* a selection's owner changed: why is 0 set, 1 window destroyed, 2 client closed */
void __bx_xfixes_selection(uint32_t atom, uint32_t owner, int why, uint32_t seltime);
void __bx_xfixes_cursor(const bx_cursor *cu);                  /* the displayed cursor changed */
int __bx_cursor_hidden(void);

/* ---- bx_xkb.c ---- */
extern int __bx_key_repeat;                 /* set while the KeyRelease of an autorepeat is delivered */
int __bx_xkb_skips_release(bx_client *c);   /* ... which this client does not want */
int __bx_xkb_repeats(void);                 /* autorepeat is on */
void __bx_xkb_state(int keycode, int event_type);   /* modifiers, locks or buttons may have changed */
void __bx_xkb_map_changed(void);

/* ---- bx_window.c ---- */
uint32_t __bx_key_state(void);              /* modifiers and buttons, as in events */
void __bx_windows_init(void);
/* brackets a change of w's shape: exposures follow */
void *__bx_tree_change_begin(bx_window *w);
void __bx_tree_change_end(void *s);
bx_window *__bx_window_get(bx_req *r, uint32_t id);
void __bx_window_destroy(bx_window *w, int send_events);
bx_window *__bx_toplevel(bx_window *w);           /* the root's child above w (or NULL for the root) */
int __bx_viewable(bx_window *w);
void __bx_abs_origin(bx_window *w, int *x, int *y);   /* interior origin in root coordinates */
/* deliver an event to every client selecting `mask` on w (all clients when
 * mask is 0 and c is given: SendEvent to one client) */
int __bx_deliver(bx_window *w, uint32_t mask, unsigned char *ev, bx_client *skip);
/* structure events: StructureNotify on w + SubstructureNotify on the parent */
void __bx_structure_event(bx_window *w, unsigned char *ev);
void __bx_expose(bx_window *w, const bx_rect *r, int n);   /* paints background + Expose */
void __bx_paint_background(bx_window *w, const bx_rect *r);   /* window coordinates */
/* the window's visible area (clipped by ancestors, and by mapped children
 * unless include_inferiors), in window coordinates; malloc'd rect list */
int __bx_visible_region(bx_window *w, int include_inferiors, bx_region *out);
/* offset of w's interior origin in its top-level's backing store */
void __bx_host_offset(bx_window *w, int *x, int *y);
/* input from the host */
void __bx_input_motion(bx_window *top, int x, int y, uint32_t state, uint32_t time);
void __bx_input_button(bx_window *top, int x, int y, int button, int press, uint32_t state, uint32_t time);
void __bx_input_key(bx_window *top, int keycode, int press, uint32_t state, uint32_t time);
void __bx_input_leave(bx_window *top, uint32_t time);
void __bx_input_focus(bx_window *top, int in);
void __bx_host_moved(bx_window *top, int x, int y, int w, int h);   /* root coordinates of the interior */
void __bx_host_close(bx_window *top);
void __bx_mapping_notify(int request, int first, int count);
void __bx_configure_top(bx_window *top, int x, int y, int w, int h);   /* as if by ConfigureWindow */
void __bx_input_cancel_grab(void);
void __bx_input_outside_click(void);
void __bx_window_client_gone(bx_client *c);
int __bx_CreateWindow(bx_req *r, uint32_t *bad);
int __bx_ChangeWindowAttributes(bx_req *r, uint32_t *bad);
int __bx_GetWindowAttributes(bx_req *r, uint32_t *bad);
int __bx_DestroyWindow(bx_req *r, uint32_t *bad);
int __bx_DestroySubwindows(bx_req *r, uint32_t *bad);
int __bx_ChangeSaveSet(bx_req *r, uint32_t *bad);
int __bx_ReparentWindow(bx_req *r, uint32_t *bad);
int __bx_MapWindow(bx_req *r, uint32_t *bad);
int __bx_MapSubwindows(bx_req *r, uint32_t *bad);
int __bx_UnmapWindow(bx_req *r, uint32_t *bad);
int __bx_UnmapSubwindows(bx_req *r, uint32_t *bad);
int __bx_ConfigureWindow(bx_req *r, uint32_t *bad);
int __bx_CirculateWindow(bx_req *r, uint32_t *bad);
int __bx_GetGeometry(bx_req *r, uint32_t *bad);
int __bx_QueryTree(bx_req *r, uint32_t *bad);
int __bx_SendEvent(bx_req *r, uint32_t *bad);
int __bx_GrabPointer(bx_req *r, uint32_t *bad);
int __bx_UngrabPointer(bx_req *r, uint32_t *bad);
int __bx_GrabButton(bx_req *r, uint32_t *bad);
int __bx_UngrabButton(bx_req *r, uint32_t *bad);
int __bx_ChangeActivePointerGrab(bx_req *r, uint32_t *bad);
int __bx_GrabKeyboard(bx_req *r, uint32_t *bad);
int __bx_UngrabKeyboard(bx_req *r, uint32_t *bad);
int __bx_GrabKey(bx_req *r, uint32_t *bad);
int __bx_UngrabKey(bx_req *r, uint32_t *bad);
int __bx_AllowEvents(bx_req *r, uint32_t *bad);
int __bx_QueryPointer(bx_req *r, uint32_t *bad);
int __bx_GetMotionEvents(bx_req *r, uint32_t *bad);
int __bx_TranslateCoordinates(bx_req *r, uint32_t *bad);
int __bx_WarpPointer(bx_req *r, uint32_t *bad);
int __bx_SetInputFocus(bx_req *r, uint32_t *bad);
int __bx_GetInputFocus(bx_req *r, uint32_t *bad);
int __bx_ClearArea(bx_req *r, uint32_t *bad);

/* ---- bx_draw.c ---- */
/* what a drawing request draws into: a drawable and the clip of its GC */
typedef struct bx_target {
  bx_drawable *d;
  uint32_t *px;       /* pixel (0,0) of the drawable; NULL: nothing to draw into */
  int stride;
  bx_region clip;     /* drawable coordinates, canonical */
  struct bx_host *host;
  int hx, hy;         /* drawable origin in the host */
  uint32_t dmask;     /* depth mask */
  bx_gc *gc;          /* may be NULL (RENDER) */
  int bx1, by1, bx2, by2;   /* bounding box of what was drawn */
} bx_target;
int __bx_target_init(bx_target *t, bx_drawable *d, bx_gc *gc);   /* 0 or an error; then target_done */
void __bx_target_done(bx_target *t);
void __bx_target_bbox(bx_target *t, int x1, int y1, int x2, int y2);   /* this area was drawn */
int __bx_draw_begin(bx_req *r, bx_target *t, uint32_t did, uint32_t gid, uint32_t *bad);
void __bx_bitmap_region(bx_pixmap *m, int ox, int oy, bx_region *g);
/* images: format 0 XYBitmap, 1 XYPixmap, 2 ZPixmap */
int __bx_image_bpp(int depth);
size_t __bx_image_stride(int format, int depth, int w);
int __bx_image_match(const bx_drawable *d, int format, int depth, int left);
void __bx_put_image(bx_target *t, int format, int depth, const unsigned char *data, size_t stride, int rows, int sx,
                    int sy, int w, int h, int dx, int dy);
int __bx_get_image_check(bx_req *r, uint32_t did, int format, int x, int y, int w, int h, uint32_t pm, bx_drawable **dp,
                         uint32_t *visual, size_t *size, uint32_t *bad);
void __bx_get_image(bx_drawable *d, int format, int x, int y, int w, int h, uint32_t pm, unsigned char *o);
bx_drawable *__bx_drawable_get(bx_req *r, uint32_t id, int *err);
void __bx_pixmap_unref(bx_pixmap *p);
void __bx_gc_free(bx_gc *g);
/* sets the clip to rects (malloc'd, taken over; n < 0: no clip) */
void __bx_gc_set_clip(bx_gc *g, bx_rect *rects, int n, int x, int y);
/* Fills rects (window coordinates, already clipped to w's area) with pixel. */
void __bx_fill_window(bx_window *w, const bx_rect *r, int n, uint32_t pixel, bx_pixmap *tile, int tx, int ty);
int __bx_CreatePixmap(bx_req *r, uint32_t *bad);
int __bx_FreePixmap(bx_req *r, uint32_t *bad);
int __bx_CreateGC(bx_req *r, uint32_t *bad);
int __bx_ChangeGC(bx_req *r, uint32_t *bad);
int __bx_CopyGC(bx_req *r, uint32_t *bad);
int __bx_SetDashes(bx_req *r, uint32_t *bad);
int __bx_SetClipRectangles(bx_req *r, uint32_t *bad);
int __bx_FreeGC(bx_req *r, uint32_t *bad);
int __bx_CopyArea(bx_req *r, uint32_t *bad);
int __bx_CopyPlane(bx_req *r, uint32_t *bad);
int __bx_PolyPoint(bx_req *r, uint32_t *bad);
int __bx_PolyLine(bx_req *r, uint32_t *bad);
int __bx_PolySegment(bx_req *r, uint32_t *bad);
int __bx_PolyRectangle(bx_req *r, uint32_t *bad);
int __bx_PolyArc(bx_req *r, uint32_t *bad);
int __bx_FillPoly(bx_req *r, uint32_t *bad);
int __bx_PolyFillRectangle(bx_req *r, uint32_t *bad);
int __bx_PolyFillArc(bx_req *r, uint32_t *bad);
int __bx_PutImage(bx_req *r, uint32_t *bad);
int __bx_GetImage(bx_req *r, uint32_t *bad);
int __bx_PolyText(bx_req *r, uint32_t *bad);
int __bx_ImageText(bx_req *r, uint32_t *bad);

/* ---- bx_wm.c: window management ---- */

/* what the window manager knows about a top-level */
typedef struct bx_wm {
  uint8_t type;              /* T_ in bx_wm.c, from _NET_WM_WINDOW_TYPE */
  uint8_t managed;           /* mapped and not override-redirect */
  uint8_t undecorated, no_resize, no_min, no_max, no_close;
  uint8_t borderless, was_borderless;   /* the client area is the whole HWND */
  uint8_t was_argb;
  uint8_t argb;              /* shown with per-pixel alpha (UpdateLayeredWindow) */
  uint8_t owned;             /* has an owner window: no taskbar button */
  uint8_t input, iconic, urgent, noactivate;
  uint8_t opacity;
  uint8_t gravity;           /* WM_NORMAL_HINTS win_gravity, 0 = NorthWest */
  uint8_t placed, no_place, moved_unmapped;
  uint8_t fs_zoomed, in_moveresize;
  int applying;
  uint32_t state, want;      /* _NET_WM_STATE bits; wanted at map time */
  uint32_t order;            /* of the first map */
  uint32_t ping_time;        /* _NET_WM_PING sent and not answered */
  int frame[4];              /* left, right, top, bottom */
  int base_w, base_h, inc_w, inc_h, asp[4], abase_w, abase_h;
  int drag_x, drag_y;        /* a sizing drag's start */
  bx_rect drag_rect;
  bx_rect restore, fs_rect;  /* before one-way maximizing; before fullscreen (HWND) */
} bx_wm;

struct bx_host;
void __bx_wm_init(void);
void __bx_wm_styles(bx_window *w, DWORD *style, DWORD *ex);
void __bx_wm_adjust(struct bx_host *h, RECT *r, DWORD style, DWORD ex);
HWND __bx_wm_owner(bx_window *w);
void __bx_wm_premap(bx_window *w);
int __bx_wm_showcmd(bx_window *w);
void __bx_wm_mapped(bx_window *w);
void __bx_wm_unmapped(bx_window *w);
void __bx_wm_remap(bx_window *w);
void __bx_wm_client_list(void);
void __bx_wm_sync(struct bx_host *h);
void __bx_wm_configure(bx_window *w, uint32_t mask, int *x, int *y, int *ww, int *hh);
void __bx_wm_property(bx_window *w, uint32_t name);
void __bx_wm_client_message(const unsigned char *ev);
void __bx_wm_focus(struct bx_host *h, int in);
void __bx_wm_close(struct bx_host *h);
int __bx_wm_msg(struct bx_host *h, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res);

/* ---- bx_host.c ---- */
typedef struct bx_host {
  HWND hwnd;
  bx_window *w;
  uint32_t *px;          /* backing store: top-down 32 bpp, width*height */
  int pw, ph;            /* its size */
  HBITMAP dib;
  bx_rect dirty;         /* area to repaint (empty when x1 >= x2) */
  int shown;
  int in_sizemove;
  int closing;
  int tracking;          /* TrackMouseEvent armed */
  int sized_by_user;     /* the last size came from Windows, not from ConfigureWindow */
  HICON icon_big, icon_small;
  HCURSOR cursor;
  HDC memdc;             /* holds dib */
  HGDIOBJ olddib;
  int updating;          /* BX itself is moving/resizing the HWND */
  int min_w, min_h, max_w, max_h;   /* WM_NORMAL_HINTS, 0 = none */
  int user_pos;          /* USPosition/PPosition given */
  bx_wm wm;
  int drops;             /* an OLE drop target */
  HBITMAP pdib;          /* ARGB windows: the pixels presented (see __bx_host_present) */
  HDC pdc;
  uint32_t *ppx;
  int ppw, pph;
  int wheel, hwheel;     /* wheel deltas not yet turned into buttons */
  struct bx_host *hprev, *hnext;
} bx_host;

int __bx_host_init(void);                          /* on the BX thread; 0 or -1 */
int __bx_host_create(bx_window *w);                /* backing store (and later the HWND) */
void __bx_host_destroy(bx_window *w);
void __bx_host_map(bx_window *w, int map);
void __bx_host_resize(bx_window *w);               /* backing store follows w's size */
void __bx_host_configure(bx_window *w);           /* the HWND follows w's position and size */
void __bx_host_damage(bx_host *h, int x1, int y1, int x2, int y2);
void __bx_host_flush(void);                       /* InvalidateRect the damaged areas */
void __bx_host_sync(bx_host *h);                  /* the X window follows the HWND */
void __bx_host_present(bx_host *h);               /* shows an ARGB window's pixels */
void __bx_host_set_icon(bx_window *w, const uint32_t *argb, int iw, int ih);
void __bx_host_title(bx_window *w);
void __bx_host_hints(bx_window *w);
void __bx_host_icon(bx_window *w);
void __bx_host_cursor(bx_window *w);              /* the pointer is in w: show its cursor */
void __bx_host_shape(bx_window *w);               /* the HWND's region follows w's bounding shape */
void __bx_host_raise(bx_window *w, int above);
void __bx_host_focus(bx_window *w);
void __bx_host_capture(int on);
void __bx_host_warp(int x, int y);
void __bx_host_bell(int percent);
int __bx_host_pump(void);                          /* dispatches pending messages */
void __bx_host_screen(int *w, int *h, int *mmw, int *mmh, int *vx, int *vy);
/* keyboard */
int __bx_keymap_get(int first, int count, int *per, uint32_t **syms);   /* malloc'd */
void __bx_modmap_get(uint8_t map[8][4]);
uint32_t __bx_keymap_keysym(int keycode, int col);
HCURSOR __bx_glyph_cursor(int glyph);
HCURSOR __bx_pixmap_cursor(bx_pixmap *src, bx_pixmap *mask, uint16_t fg[3], uint16_t bg[3], int hx, int hy);
/* clipboard bridge */
void __bx_clip_init(void);
HWND __bx_clip_hwnd(void);
void __bx_clip_poll(void);                        /* advances the transfers; once per turn of the loop */
void __bx_clip_owner_changed(uint32_t selection, bx_client *owner_client, uint32_t owner_win);
void __bx_clip_owner_gone(uint32_t selection);    /* its window or connection ended */
int __bx_clip_has_windows(uint32_t selection);
int __bx_clip_convert(bx_client *requestor, uint32_t selection, uint32_t target, uint32_t property,
                      uint32_t win, uint32_t time);   /* 1 if it answered */
void __bx_clip_selection_notify(const unsigned char *ev);   /* events sent to BX's own window */
void __bx_clip_client_message(const unsigned char *ev);
void __bx_clip_prop_deleted(bx_window *w, uint32_t name);
void __bx_clip_prop_set(bx_window *w, uint32_t name);
void __bx_clip_mapped(bx_window *top);
void __bx_clip_drop_target(bx_window *top);
void __bx_clip_drop_revoke(HWND hwnd);
#define BX_CLIP_WINDOW 0x201u
uint16_t *__bx_to_utf16(const unsigned char *s, size_t n, int latin1);
unsigned char *__bx_from_utf16(const uint16_t *w, size_t n, int latin1, size_t *outlen);

/* ---- bx_desk.c: RESOURCE_MANAGER from the Windows settings ---- */
int __bx_desk_dpi(void);
void __bx_desk_init(void);
void __bx_desk_changed(int dpi);   /* dpi 0: as before */

/* ---- bx_image.c: PNG, pixels 0xAARRGGBB ---- */
uint32_t *__bx_png_decode(const unsigned char *in, size_t n, int *pw, int *ph);
unsigned char *__bx_png_encode(const uint32_t *argb, int w, int h, int alpha, size_t *len);

uint32_t __bx_host_subpixel(void);                 /* RENDER's subpixel order, 0 unknown */

/* ---- bx_cursor.c ---- */
/* Both add the cursor resource; 0 or an error. px (malloc'd, premultiplied
 * ARGB) is taken over. */
int __bx_cursor_new_argb(bx_client *c, uint32_t cid, uint32_t *px, int w, int h, int hx, int hy);
int __bx_cursor_new_anim(bx_client *c, uint32_t cid, bx_cursor **frames, const uint32_t *ms, int n);
void __bx_cursor_shown(bx_cursor *cu);    /* cu (NULL: another) is now the displayed cursor */
void __bx_cursor_release(bx_cursor *cu);
bx_cursor *__bx_cursor_current(void);     /* the displayed cursor; NULL: the default arrow */
/* its image, malloc'd premultiplied ARGB; NULL if there is none */
uint32_t *__bx_cursor_image(bx_cursor *cu, int *w, int *h, int *hx, int *hy);
void __bx_cursor_become(bx_cursor *d, bx_cursor *s);   /* every use of d shows s from now on */

#endif
