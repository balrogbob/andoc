/* proto.c - X11 protocol checks for BX: proto.exe l|B
 *
 * Built for x86_64-windows-posix it runs against BX (under Wine); built
 * natively it runs against Xvfb, the reference. Lines:
 *   ok NAME / FAIL NAME: why     checks of what the protocol specifies
 *   REF NAME VALUE               results that must equal the reference
 *                                server's (event sequences, pixel hashes)
 * and a last line "proto: N passed, M failed". The connections are left
 * open at exit on purpose: the process must still exit normally. */
#include "xproto.h"

static int npass, nfail;
static int is_bx;

#define CHECK(name, cond, ...)                 \
  do {                                         \
    if (cond) {                                \
      npass++;                                 \
      printf("ok %s\n", name);                 \
    } else {                                   \
      nfail++;                                 \
      printf("FAIL %s: ", name);               \
      printf(__VA_ARGS__);                     \
      printf("\n");                            \
    }                                          \
  } while (0)

/* symbolic names of windows for event traces */
static struct {
  uint32_t id;
  const char *name;
} names[64];
static int nnames;
static void name_window(uint32_t id, const char *n) {
  if (nnames < 64) {
    names[nnames].id = id;
    names[nnames++].name = n;
  }
}
static const char *wname(xc *c, uint32_t id) {
  static char buf[4][32];
  static int k;
  if (id == 0)
    return "None";
  if (id == c->root)
    return "root";
  for (int i = 0; i < nnames; i++)
    if (names[i].id == id)
      return names[i].name;
  k = (k + 1) % 4;
  snprintf(buf[k], sizeof buf[k], "?%x", id);
  return buf[k];
}

/* prints every queued event (after a round trip) as one REF line */
static void trace(xc *c, const char *name) {
  xc_sync(c);
  char line[4096];
  size_t o = 0;
  o += (size_t)snprintf(line + o, sizeof line - o, "REF %s", name);
  unsigned char ev[32];
  while (xc_event(c, 0, ev, 0) && o < sizeof line - 200) {
    int t = ev[0] & 0x7f;
    const char *sent = ev[0] & 0x80 ? "!" : "";
    switch (t) {
    case 12:   /* Expose */
      o += (size_t)snprintf(line + o, sizeof line - o, " Expose%s(%s %d,%d %dx%d c%d)", sent, wname(c, x32(c, ev + 4)),
                            x16(c, ev + 8), x16(c, ev + 10), x16(c, ev + 12), x16(c, ev + 14), x16(c, ev + 16));
      break;
    case 13:   /* GraphicsExpose */
      o += (size_t)snprintf(line + o, sizeof line - o, " GExpose(%d,%d %dx%d c%d op%d)", x16(c, ev + 8), x16(c, ev + 10),
                            x16(c, ev + 12), x16(c, ev + 14), x16(c, ev + 18), ev[20]);
      break;
    case 14:
      o += (size_t)snprintf(line + o, sizeof line - o, " NoExpose(op%d)", ev[10]);
      break;
    case 17:
      o += (size_t)snprintf(line + o, sizeof line - o, " Destroy(%s on %s)", wname(c, x32(c, ev + 8)),
                            wname(c, x32(c, ev + 4)));
      break;
    case 18:
      o += (size_t)snprintf(line + o, sizeof line - o, " Unmap(%s on %s)", wname(c, x32(c, ev + 8)),
                            wname(c, x32(c, ev + 4)));
      break;
    case 19:
      o += (size_t)snprintf(line + o, sizeof line - o, " Map(%s on %s)", wname(c, x32(c, ev + 8)),
                            wname(c, x32(c, ev + 4)));
      break;
    case 20:
      o += (size_t)snprintf(line + o, sizeof line - o, " MapRequest(%s parent %s)", wname(c, x32(c, ev + 8)),
                            wname(c, x32(c, ev + 4)));
      break;
    case 22:
      o += (size_t)snprintf(line + o, sizeof line - o, " Configure(%s on %s above %s %d,%d %dx%d bw%d)",
                            wname(c, x32(c, ev + 8)), wname(c, x32(c, ev + 4)), wname(c, x32(c, ev + 12)),
                            (int16_t)x16(c, ev + 16), (int16_t)x16(c, ev + 18), x16(c, ev + 20), x16(c, ev + 22),
                            x16(c, ev + 24));
      break;
    case 23:
      o += (size_t)snprintf(line + o, sizeof line - o, " ConfigureRequest(%s mask %x)", wname(c, x32(c, ev + 8)),
                            x16(c, ev + 26));
      break;
    case 24:
      o += (size_t)snprintf(line + o, sizeof line - o, " Gravity(%s %d,%d)", wname(c, x32(c, ev + 8)),
                            (int16_t)x16(c, ev + 12), (int16_t)x16(c, ev + 14));
      break;
    case 26:
      o += (size_t)snprintf(line + o, sizeof line - o, " Circulate(%s place %d)", wname(c, x32(c, ev + 8)), ev[16]);
      break;
    case 21:
      o += (size_t)snprintf(line + o, sizeof line - o, " Reparent(%s to %s %d,%d)", wname(c, x32(c, ev + 8)),
                            wname(c, x32(c, ev + 12)), (int16_t)x16(c, ev + 16), (int16_t)x16(c, ev + 18));
      break;
    case 28:
      o += (size_t)snprintf(line + o, sizeof line - o, " Property(%s state %d)", wname(c, x32(c, ev + 4)), ev[16]);
      break;
    case 16:
      o += (size_t)snprintf(line + o, sizeof line - o, " Create(%s in %s)", wname(c, x32(c, ev + 8)),
                            wname(c, x32(c, ev + 4)));
      break;
    case 15:
      o += (size_t)snprintf(line + o, sizeof line - o, " Visibility(%s %d)", wname(c, x32(c, ev + 4)), ev[8]);
      break;
    default:
      o += (size_t)snprintf(line + o, sizeof line - o, " ev%d", t);
      break;
    }
  }
  printf("%s\n", line);
}

static int expect_error(xc *c, uint16_t seq, int code, uint32_t bad, int major) {
  xc_sync(c);
  xerr e;
  if (!xc_take_error(c, seq, &e))
    return 0;
  return e.code == code && (bad == 0xffffffffu || e.bad == bad) && (major < 0 || e.major == major);
}

static int no_errors(xc *c) {
  xc_sync(c);
  int n = c->nerr;
  for (int i = 0; i < n; i++)
    printf("  error %d major %d minor %d bad %x seq %u\n", c->err[i].code, c->err[i].major, c->err[i].minor,
           c->err[i].bad, c->err[i].seq);
  c->nerr = 0;
  return n == 0;
}

static uint32_t top;

/* ---- setup ---- */
static void t_setup(xc *c) {
  CHECK("setup.depth", c->root_depth == 24, "root depth %d", c->root_depth);
  CHECK("setup.keycodes", c->min_kc == 8 && c->max_kc == 255, "%d..%d", c->min_kc, c->max_kc);
  CHECK("setup.max_request", c->max_req >= 4096, "%u", c->max_req);
  CHECK("setup.ids", c->mask != 0 && (c->base & c->mask) == 0, "base %x mask %x", c->base, c->mask);
  /* pixmap formats and the root visual */
  unsigned char *p = c->setup;
  uint16_t vlen = x16(c, p + 24);
  uint8_t nformats = p[29];
  unsigned char *f = p + 40 + ((vlen + 3u) & ~3u);
  int f1 = 0, f24 = 0, f32 = 0;
  for (int i = 0; i < nformats; i++, f += 8) {
    if (f[0] == 1 && f[1] == 1 && f[2] == 32)
      f1 = 1;
    if (f[0] == 24 && f[1] == 32 && f[2] == 32)
      f24 = 1;
    if (f[0] == 32 && f[1] == 32 && f[2] == 32)
      f32 = 1;
  }
  CHECK("setup.formats", f1 && f24 && f32, "1:%d 24:%d 32:%d", f1, f24, f32);
  unsigned char *scr = f;
  uint8_t ndepths = scr[39];
  unsigned char *d = scr + 40;
  int found = 0;
  for (int i = 0; i < ndepths; i++) {
    uint16_t nv = x16(c, d + 2);
    unsigned char *v = d + 8;
    for (int j = 0; j < nv; j++, v += 24)
      if (x32(c, v) == c->root_visual)
        found = d[0] == 24 && v[4] == 4 && x32(c, v + 8) == 0xff0000 && x32(c, v + 12) == 0xff00 &&
                x32(c, v + 16) == 0xff && v[5] == 8;
    d += 8 + 24 * nv;
  }
  CHECK("setup.visual", found, "root visual is not 24-bit TrueColor ff0000/ff00/ff");
  printf("REF setup.white_black %x %x\n", c->white, c->black);
}

/* ---- atoms ---- */
static void t_atoms(xc *c) {
  CHECK("atom.predefined", xc_intern(c, "PRIMARY", 0) == 1 && xc_intern(c, "WM_NAME", 0) == 39 &&
                               xc_intern(c, "WM_TRANSIENT_FOR", 1) == 68,
        "wrong predefined atoms");
  CHECK("atom.only_if_exists", xc_intern(c, "BX_TEST_NO_SUCH_ATOM_Q", 1) == 0, "nonzero");
  uint32_t a = xc_intern(c, "BX_TEST_ATOM", 0);
  CHECK("atom.stable", a > 68 && xc_intern(c, "BX_TEST_ATOM", 1) == a, "atom %u", a);
  rq_begin(c, 17, 0);
  rq32(c, a);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("atom.name", r && x16(c, r + 8) == 12 && memcmp(r + 32, "BX_TEST_ATOM", 12) == 0, "bad GetAtomName");
  free(r);
  rq_begin(c, 17, 0);
  rq32(c, 0x7ffffff0u);
  uint16_t s = rq_send(c);
  CHECK("atom.bad", expect_error(c, s, 5, 0x7ffffff0u, 17), "no BadAtom");
  rq_begin(c, 16, 2);   /* only-if-exists must be a BOOL */
  rq16(c, 1);
  rq16(c, 0);
  rqbytes(c, "x", 1);
  s = rq_send(c);
  CHECK("atom.bad_bool", expect_error(c, s, 2, 2, 16), "no BadValue");
}

/* ---- windows ---- */
static void t_windows(xc *c) {
  uint32_t w = xc_id(c);
  uint32_t vals[] = {0x00ff00, 0x0000ff, 0x20000 | 0x8000};   /* bg pixel, border pixel, events */
  xc_create_window(c, w, top, 5, 6, 50, 40, 2, 1, 0x2 | 0x8 | 0x800, vals);
  name_window(w, "w");
  CHECK("window.create", no_errors(c), "errors");
  rq_begin(c, 14, 0);
  rq32(c, w);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("window.geometry",
        r && r[1] == 24 && x32(c, r + 8) == c->root && x16(c, r + 12) == 5 && x16(c, r + 14) == 6 &&
            x16(c, r + 16) == 50 && x16(c, r + 18) == 40 && x16(c, r + 20) == 2,
        "bad GetGeometry");
  free(r);
  rq_begin(c, 3, 0);
  rq32(c, w);
  r = xc_reply(c, rq_send(c));
  CHECK("window.attributes", r && x16(c, r + 12) == 1 && r[26] == 0 && x32(c, r + 36) == (0x20000 | 0x8000),
        "class %d map_state %d mask %x", r ? x16(c, r + 12) : -1, r ? r[26] : -1, r ? x32(c, r + 36) : 0);
  free(r);
  rq_begin(c, 15, 0);
  rq32(c, top);
  r = xc_reply(c, rq_send(c));
  int has = 0;
  if (r)
    for (int i = 0; i < x16(c, r + 16); i++)
      if (x32(c, r + 32 + 4 * i) == w)
        has = 1;
  CHECK("window.tree", r && x32(c, r + 8) == c->root && x32(c, r + 12) == c->root && has, "bad QueryTree");
  free(r);
  rq_begin(c, 40, 0);
  rq32(c, w);
  rq32(c, c->root);
  rq16(c, 0);
  rq16(c, 0);
  r = xc_reply(c, rq_send(c));
  CHECK("window.translate", r && (int16_t)x16(c, r + 12) == 10 + 5 + 2 && (int16_t)x16(c, r + 14) == 10 + 6 + 2,
        "got %d,%d", r ? (int16_t)x16(c, r + 12) : 0, r ? (int16_t)x16(c, r + 14) : 0);
  free(r);

  /* events */
  xc_drop_events(c);
  xc_simple(c, 8, w);   /* MapWindow */
  trace(c, "event.map");
  rq_begin(c, 12, 0);   /* ConfigureWindow x, width */
  rq32(c, w);
  rq16(c, 0x1 | 0x4);
  rq16(c, 0);
  rq32(c, 7);
  rq32(c, 60);
  rq_send(c);
  trace(c, "event.configure");
  /* bit gravity NorthWest keeps the contents: only the new strips */
  uint32_t bg = 1;
  rq_begin(c, 2, 0);
  rq32(c, w);
  rq32(c, 0x10);
  rq32(c, bg);
  rq_send(c);
  rq_begin(c, 12, 0);
  rq32(c, w);
  rq16(c, 0x4 | 0x8);
  rq16(c, 0);
  rq32(c, 70);
  rq32(c, 50);
  rq_send(c);
  trace(c, "event.configure_nw");

  /* siblings: map a over part of w, then b; unmap b; raise w */
  uint32_t a = xc_id(c), b = xc_id(c);
  uint32_t va[] = {0xff0000, 0x8000 | 0x20000};
  xc_create_window(c, a, top, 20, 20, 40, 30, 0, 1, 0x2 | 0x800, va);
  xc_create_window(c, b, top, 30, 10, 30, 60, 1, 1, 0x2 | 0x800, va);
  name_window(a, "a");
  name_window(b, "b");
  xc_simple(c, 8, a);
  xc_simple(c, 8, b);
  trace(c, "event.siblings_map");
  xc_simple(c, 10, b);   /* UnmapWindow */
  trace(c, "event.siblings_unmap");
  rq_begin(c, 12, 0);
  rq32(c, w);
  rq16(c, 0x40);
  rq16(c, 0);
  rq32(c, 0);   /* Above */
  rq_send(c);
  trace(c, "event.raise");
  rq_begin(c, 13, 0);   /* CirculateWindow LowerHighest */
  rq32(c, top);
  rq_send(c);
  trace(c, "event.circulate");
  rq_begin(c, 61, 1);   /* ClearArea exposures */
  rq32(c, a);
  rq16(c, 5);
  rq16(c, 5);
  rq16(c, 10);
  rq16(c, 0);
  rq_send(c);
  trace(c, "event.cleararea");
  /* children are destroyed first (DestroyNotify order) */
  uint32_t k1 = xc_id(c), k2 = xc_id(c);
  uint32_t vk[] = {0x20000};
  xc_create_window(c, k1, b, 0, 0, 5, 5, 0, 1, 0x800, vk);
  xc_create_window(c, k2, k1, 0, 0, 5, 5, 0, 1, 0x800, vk);
  name_window(k1, "k1");
  name_window(k2, "k2");
  xc_sync(c);
  xc_drop_events(c);
  xc_simple(c, 4, b);   /* DestroyWindow */
  trace(c, "event.destroy");
  xc_simple(c, 4, a);
  trace(c, "event.destroy_a");
  /* reparent w into a new window */
  uint32_t p = xc_id(c);
  xc_create_window(c, p, top, 100, 0, 80, 80, 0, 1, 0x800, vk);
  name_window(p, "p");
  rq_begin(c, 7, 0);
  rq32(c, w);
  rq32(c, p);
  rq16(c, 3);
  rq16(c, 4);
  rq_send(c);
  trace(c, "event.reparent");
  xc_simple(c, 4, p);
  xc_sync(c);
  xc_drop_events(c);

  /* errors */
  uint16_t s = xc_simple(c, 8, c->base | 0x1ffff);   /* MapWindow of an unused id */
  CHECK("error.badwindow", expect_error(c, s, 3, c->base | 0x1ffff, 8), "no BadWindow");
  rq_begin(c, 14, 0);
  rq32(c, c->base | 0x1fffe);
  s = rq_send(c);
  CHECK("error.baddrawable", expect_error(c, s, 9, c->base | 0x1fffe, 14), "no BadDrawable");
  uint32_t dup = xc_id(c);
  xc_create_window(c, dup, top, 0, 0, 1, 1, 0, 1, 0, NULL);
  s = xc_create_window(c, dup, top, 0, 0, 1, 1, 0, 1, 0, NULL);
  CHECK("error.badidchoice", expect_error(c, s, 14, dup, 1), "no BadIDChoice");
  s = xc_create_window(c, xc_id(c), top, 0, 0, 1, 1, 0, 3, 0, NULL);
  CHECK("error.badvalue_class", expect_error(c, s, 2, 3, 1), "no BadValue");
  s = xc_create_window(c, xc_id(c), top, 0, 0, 0, 1, 0, 1, 0, NULL);
  CHECK("error.badvalue_size", expect_error(c, s, 2, 0xffffffffu, 1), "no BadValue for width 0");
  unsigned char bad[8];
  memset(bad, 0, sizeof bad);
  bad[0] = 125;   /* unused core opcode */
  w16(c, bad + 2, 1);
  s = rq_raw(c, bad, 4);
  CHECK("error.badrequest", expect_error(c, s, 1, 0xffffffffu, 125), "no BadRequest");
  unsigned char ml[12];
  memset(ml, 0, sizeof ml);
  ml[0] = 8;   /* MapWindow with 3 words */
  w16(c, ml + 2, 3);
  w32(c, ml + 4, w);
  s = rq_raw(c, ml, 12);
  CHECK("error.badlength", expect_error(c, s, 16, 0xffffffffu, 8), "no BadLength");
  rq_begin(c, 2, 0);
  rq32(c, w);
  rq32(c, 0x800);
  rq32(c, 0x80000000u);   /* an event mask bit that does not exist */
  s = rq_send(c);
  xc_sync(c);
  xerr e;
  printf("REF error.event_mask_bit31 %d\n", xc_take_error(c, s, &e) ? e.code : 0);
  CHECK("error.none_after", no_errors(c), "stray errors");
  xc_simple(c, 4, dup);   /* w went with p */
  xc_sync(c);
  xc_drop_events(c);
}

/* ---- properties ---- */
static void t_props(xc *c) {
  uint32_t w = xc_id(c);
  uint32_t vals[] = {0x400000};   /* PropertyChange */
  xc_create_window(c, w, top, 0, 0, 10, 10, 0, 1, 0x800, vals);
  name_window(w, "pw");
  uint32_t P = xc_intern(c, "BX_TEST_PROP", 0), STRING = 31, INTEGER = 19;
  xc_change_property(c, 0, w, P, STRING, 8, "hello", 5);
  xc_change_property(c, 2, w, P, STRING, 8, " world", 6);
  xc_change_property(c, 1, w, P, STRING, 8, ">", 1);
  rq_begin(c, 20, 0);
  rq32(c, w);
  rq32(c, P);
  rq32(c, 0);
  rq32(c, 0);
  rq32(c, 100);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("prop.modes", r && r[1] == 8 && x32(c, r + 8) == STRING && x32(c, r + 16) == 12 &&
                          memcmp(r + 32, ">hello world", 12) == 0 && x32(c, r + 12) == 0,
        "bad value");
  free(r);
  rq_begin(c, 20, 0);
  rq32(c, w);
  rq32(c, P);
  rq32(c, 0);
  rq32(c, 1);
  rq32(c, 1);
  r = xc_reply(c, rq_send(c));
  CHECK("prop.offset", r && x32(c, r + 16) == 4 && memcmp(r + 32, "lo w", 4) == 0 && x32(c, r + 12) == 4,
        "bad partial read");
  free(r);
  rq_begin(c, 20, 0);
  rq32(c, w);
  rq32(c, P);
  rq32(c, INTEGER);
  rq32(c, 0);
  rq32(c, 100);
  r = xc_reply(c, rq_send(c));
  CHECK("prop.type_mismatch", r && x32(c, r + 8) == STRING && r[1] == 8 && x32(c, r + 12) == 12 && x32(c, r + 16) == 0,
        "bad mismatch reply");
  free(r);
  rq_begin(c, 20, 0);   /* offset beyond the end */
  rq32(c, w);
  rq32(c, P);
  rq32(c, 0);
  rq32(c, 4);
  rq32(c, 1);
  uint16_t s = rq_send(c);
  CHECK("prop.bad_offset", expect_error(c, s, 2, 4, 20), "no BadValue");
  uint16_t v16[3] = {0x1234, 0xabcd, 7};
  uint32_t v32[2] = {0x11223344, 0xdeadbeef};
  uint32_t P16 = xc_intern(c, "BX_TEST_P16", 0), P32 = xc_intern(c, "BX_TEST_P32", 0);
  xc_change_property(c, 0, w, P16, INTEGER, 16, v16, 3);
  xc_change_property(c, 0, w, P32, INTEGER, 32, v32, 2);
  rq_begin(c, 20, 0);
  rq32(c, w);
  rq32(c, P16);
  rq32(c, 0);
  rq32(c, 0);
  rq32(c, 10);
  r = xc_reply(c, rq_send(c));
  CHECK("prop.format16", r && r[1] == 16 && x32(c, r + 16) == 3 && x16(c, r + 32) == 0x1234 && x16(c, r + 34) == 0xabcd,
        "bad 16-bit value");
  free(r);
  rq_begin(c, 20, 1);   /* delete after reading */
  rq32(c, w);
  rq32(c, P32);
  rq32(c, 0);
  rq32(c, 0);
  rq32(c, 10);
  r = xc_reply(c, rq_send(c));
  CHECK("prop.format32", r && r[1] == 32 && x32(c, r + 16) == 2 && x32(c, r + 32) == 0x11223344 &&
                             x32(c, r + 36) == 0xdeadbeef,
        "bad 32-bit value");
  free(r);
  s = xc_change_property(c, 2, w, P16, INTEGER, 32, v32, 1);
  CHECK("prop.append_badmatch", expect_error(c, s, 8, 0xffffffffu, 18), "no BadMatch");
  s = xc_change_property(c, 0, w, P16, INTEGER, 7, v32, 0);
  CHECK("prop.badformat", expect_error(c, s, 2, 7, 18), "no BadValue");
  s = xc_change_property(c, 0, w, 0x7ffffff0u, INTEGER, 8, "x", 1);
  CHECK("prop.badatom", expect_error(c, s, 5, 0x7ffffff0u, 18), "no BadAtom");
  rq_begin(c, 21, 0);
  rq32(c, w);
  r = xc_reply(c, rq_send(c));
  int n = r ? x16(c, r + 8) : -1;
  int seen = 0;
  for (int i = 0; i < n; i++) {
    uint32_t a = x32(c, r + 32 + 4 * i);
    seen += a == P || a == P16;
  }
  CHECK("prop.list", n == 2 && seen == 2, "ListProperties gave %d", n);
  free(r);
  /* rotate three properties by one */
  uint32_t R[3] = {xc_intern(c, "BX_R0", 0), xc_intern(c, "BX_R1", 0), xc_intern(c, "BX_R2", 0)};
  for (int i = 0; i < 3; i++)
    xc_change_property(c, 0, w, R[i], STRING, 8, i == 0 ? "a" : i == 1 ? "b" : "c", 1);
  rq_begin(c, 114, 0);
  rq32(c, w);
  rq16(c, 3);
  rq16(c, 1);
  for (int i = 0; i < 3; i++)
    rq32(c, R[i]);
  rq_send(c);
  char got[4] = {0};
  for (int i = 0; i < 3; i++) {
    rq_begin(c, 20, 0);
    rq32(c, w);
    rq32(c, R[i]);
    rq32(c, 0);
    rq32(c, 0);
    rq32(c, 1);
    r = xc_reply(c, rq_send(c));
    got[i] = r && x32(c, r + 16) == 1 ? (char)r[32] : '?';
    free(r);
  }
  CHECK("prop.rotate", strcmp(got, "cab") == 0, "got %s", got);
  rq_begin(c, 19, 0);
  rq32(c, w);
  rq32(c, P);
  rq_send(c);
  rq_begin(c, 20, 0);
  rq32(c, w);
  rq32(c, P);
  rq32(c, 0);
  rq32(c, 0);
  rq32(c, 1);
  r = xc_reply(c, rq_send(c));
  CHECK("prop.deleted", r && x32(c, r + 8) == 0 && r[1] == 0, "still there");
  free(r);
  trace(c, "prop.events");
  xc_simple(c, 4, w);
  xc_sync(c);
  xc_drop_events(c);
}

/* ---- SendEvent and selections (two connections) ---- */
static void t_selections(xc *c, xc *d) {
  uint32_t w1 = xc_id(c), w2 = xc_id(d);
  xc_create_window(c, w1, top, 0, 0, 5, 5, 0, 1, 0, NULL);
  xc_create_window(d, w2, c->root, 0, 0, 5, 5, 0, 1, 0, NULL);
  xc_sync(c);
  xc_sync(d);
  uint32_t SEL = xc_intern(c, "BX_TEST_SELECTION", 0), PROP = xc_intern(c, "BX_TEST_SELPROP", 0);
  rq_begin(c, 22, 0);
  rq32(c, w1);
  rq32(c, SEL);
  rq32(c, 0);
  rq_send(c);
  rq_begin(d, 23, 0);
  rq32(d, SEL);
  unsigned char *r = xc_reply(d, rq_send(d));
  CHECK("sel.owner", r && x32(d, r + 8) == w1, "owner %x", r ? x32(d, r + 8) : 0);
  free(r);
  rq_begin(d, 24, 0);
  rq32(d, w2);
  rq32(d, SEL);
  rq32(d, 31);
  rq32(d, PROP);
  rq32(d, 0);
  rq_send(d);
  xc_sync(d);
  unsigned char ev[32];
  int got = xc_event(c, 30, ev, 3000);
  CHECK("sel.request", got && x32(c, ev + 8) == w1 && x32(c, ev + 12) == w2 && x32(c, ev + 16) == SEL &&
                           x32(c, ev + 20) == 31 && x32(c, ev + 24) == PROP,
        "no or bad SelectionRequest");
  /* the owner answers with SendEvent SelectionNotify */
  unsigned char sn[32];
  memset(sn, 0, sizeof sn);
  sn[0] = 31;
  w32(c, sn + 8, w2);
  w32(c, sn + 12, SEL);
  w32(c, sn + 16, 31);
  w32(c, sn + 20, 0);
  rq_begin(c, 25, 0);
  rq32(c, w2);
  rq32(c, 0);
  rqbytes(c, sn, 32);
  rq_send(c);
  xc_sync(c);
  got = xc_event(d, 31, ev, 3000);
  CHECK("sel.notify_sent", got && ev[0] == (31 | 0x80) && x32(d, ev + 8) == w2 && x32(d, ev + 20) == 0,
        "no SelectionNotify with the sent flag");
  rq_begin(d, 22, 0);
  rq32(d, w2);
  rq32(d, SEL);
  rq32(d, 0);
  rq_send(d);
  xc_sync(d);
  got = xc_event(c, 29, ev, 3000);
  CHECK("sel.clear", got && x32(c, ev + 8) == w1 && x32(c, ev + 12) == SEL, "no SelectionClear");
  /* no owner: SelectionNotify with property None from the server */
  uint32_t SEL2 = xc_intern(c, "BX_TEST_SELECTION_NOBODY", 0);
  rq_begin(c, 24, 0);
  rq32(c, w1);
  rq32(c, SEL2);
  rq32(c, 31);
  rq32(c, PROP);
  rq32(c, 0);
  rq_send(c);
  got = xc_event(c, 31, ev, 3000);
  CHECK("sel.none", got && ev[0] == 31 && x32(c, ev + 8) == w1 && x32(c, ev + 20) == 0, "no SelectionNotify None");
  /* ClientMessage by SendEvent with an empty mask goes to the owner */
  unsigned char cm[32];
  memset(cm, 0, sizeof cm);
  cm[0] = 33;
  cm[1] = 32;
  w32(d, cm + 4, w1);
  w32(d, cm + 8, PROP);
  w32(d, cm + 12, 0x01020304);
  rq_begin(d, 25, 0);
  rq32(d, w1);
  rq32(d, 0);
  rqbytes(d, cm, 32);
  rq_send(d);
  xc_sync(d);
  got = xc_event(c, 33, ev, 3000);
  CHECK("sendevent.clientmessage", got && ev[0] == (33 | 0x80) && x32(c, ev + 4) == w1 && x32(c, ev + 12) == 0x01020304,
        "no ClientMessage");
  /* the other client goes: its selection and windows go with it */
  rq_begin(c, 2, 0);
  rq32(c, c->root);
  rq32(c, 0x800);
  rq32(c, 0x80000);   /* SubstructureNotify on the root */
  rq_send(c);
  xc_sync(c);
  xc_drop_events(c);
  xc_close(d);
  double t0 = xc_now();
  int destroyed = 0;
  while (xc_now() - t0 < 3 && !destroyed) {
    if (xc_event(c, 17, ev, 200) && x32(c, ev + 8) == w2)
      destroyed = 1;
  }
  CHECK("disconnect.destroy", destroyed, "no DestroyNotify for the closed client's window");
  rq_begin(c, 23, 0);
  rq32(c, SEL);
  r = xc_reply(c, rq_send(c));
  CHECK("disconnect.selection", r && x32(c, r + 8) == 0, "owner %x", r ? x32(c, r + 8) : 0);
  free(r);
  rq_begin(c, 2, 0);
  rq32(c, c->root);
  rq32(c, 0x800);
  rq32(c, 0);
  rq_send(c);
  xc_simple(c, 4, w1);
  xc_sync(c);
  xc_drop_events(c);
}

/* ---- drawing and images ---- */
static uint32_t pm_create(xc *c, int w, int h) {
  uint32_t p = xc_id(c);
  rq_begin(c, 53, 24);
  rq32(c, p);
  rq32(c, top);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq_send(c);
  return p;
}
static void gc_fg(xc *c, uint32_t gc, uint32_t fg) {
  rq_begin(c, 56, 0);
  rq32(c, gc);
  rq32(c, 0x4);
  rq32(c, fg);
  rq_send(c);
}
static void fill(xc *c, uint32_t d, uint32_t gc, int x, int y, int w, int h) {
  rq_begin(c, 70, 0);
  rq32(c, d);
  rq32(c, gc);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  rq_send(c);
}
static void ref_hash(xc *c, const char *name, uint32_t d, int w, int h) {
  uint32_t *px = xc_get_image(c, d, 0, 0, w, h, NULL);
  printf("REF %s %08x\n", name, px ? fnv32(px, (size_t)w * h * 4) : 0);
  if (px && getenv("BX_DUMP")) {
    char fn[256];
    snprintf(fn, sizeof fn, "%s/%s-%c.ppm", getenv("BX_DUMP"), name, c->msb ? 'B' : 'l');
    FILE *f = fopen(fn, "wb");
    if (f) {
      fprintf(f, "P6 %d %d 255\n", w, h);
      for (int i = 0; i < w * h; i++) {
        unsigned char rgb[3] = {(unsigned char)(px[i] >> 16), (unsigned char)(px[i] >> 8), (unsigned char)px[i]};
        fwrite(rgb, 1, 3, f);
      }
      fclose(f);
    }
  }
  free(px);
}

static void t_draw(xc *c) {
  int W = 64, H = 64;
  uint32_t pm = pm_create(c, W, H), gc = xc_id(c);
  uint32_t gv[] = {0, 0};   /* foreground, graphics exposures off */
  xc_create_gc(c, gc, pm, 0x4 | 0x10000, gv);
  fill(c, pm, gc, 0, 0, W, H);
  gc_fg(c, gc, 0xff0000);
  fill(c, pm, gc, 10, 10, 20, 20);
  gc_fg(c, gc, 0x00ff00);
  rq_begin(c, 64, 0);   /* PolyPoint */
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, 1);
  rq16(c, 1);
  rq_send(c);
  gc_fg(c, gc, 0x0000ff);
  rq_begin(c, 65, 0);   /* PolyLine */
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, 0);
  rq16(c, 40);
  rq16(c, 63);
  rq16(c, 40);
  rq_send(c);
  rq_begin(c, 62, 0);   /* CopyArea */
  rq32(c, pm);
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, 10);
  rq16(c, 10);
  rq16(c, 40);
  rq16(c, 0);
  rq16(c, 5);
  rq16(c, 5);
  rq_send(c);
  uint32_t *px = xc_get_image(c, pm, 0, 0, W, H, NULL);
  int bad = -1;
  for (int y = 0; px && y < H && bad < 0; y++)
    for (int x = 0; x < W && bad < 0; x++) {
      uint32_t e = 0;
      if (x >= 10 && x < 30 && y >= 10 && y < 30)
        e = 0xff0000;
      if (x == 1 && y == 1)
        e = 0x00ff00;
      if (y == 40)
        e = 0x0000ff;
      if (x >= 40 && x < 45 && y < 5)
        e = 0xff0000;
      if (px[y * W + x] != e)
        bad = y * W + x;
    }
  CHECK("draw.basic", px && bad < 0, "pixel %d,%d is %06x", bad % W, bad / W, px && bad >= 0 ? px[bad] : 0);
  free(px);

  /* PutImage ZPixmap round trip */
  rq_begin(c, 72, 2);
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, 3);
  rq16(c, 2);
  rq16(c, 8);
  rq16(c, 4);
  rq8(c, 0);
  rq8(c, 24);
  rq16(c, 0);
  for (int i = 0; i < 6; i++) {
    uint32_t v = 0x010203u * (uint32_t)(i + 1);
    unsigned char b[4];
    if (c->image_order) {
      b[0] = (unsigned char)(v >> 24);
      b[1] = (unsigned char)(v >> 16);
      b[2] = (unsigned char)(v >> 8);
      b[3] = (unsigned char)v;
    } else {
      b[0] = (unsigned char)v;
      b[1] = (unsigned char)(v >> 8);
      b[2] = (unsigned char)(v >> 16);
      b[3] = (unsigned char)(v >> 24);
    }
    rqbytes(c, b, 4);
  }
  rq_send(c);
  px = xc_get_image(c, pm, 8, 4, 3, 2, NULL);
  int okp = px != NULL;
  for (int i = 0; px && i < 6; i++)
    okp &= px[i] == 0x010203u * (uint32_t)(i + 1);
  CHECK("image.putget", okp, "round trip differs");
  free(px);

  /* XYBitmap with foreground/background */
  uint32_t bv[] = {0xffffff, 0x000080};
  rq_begin(c, 56, 0);
  rq32(c, gc);
  rq32(c, 0x4 | 0x8);
  rq32(c, bv[0]);
  rq32(c, bv[1]);
  rq_send(c);
  rq_begin(c, 72, 0);   /* XYBitmap 8x2, left pad 0 */
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, 8);
  rq16(c, 2);
  rq16(c, 50);
  rq16(c, 50);
  rq8(c, 0);
  rq8(c, 1);
  rq16(c, 0);
  unsigned char bits[8] = {0x81, 0, 0, 0, 0x0f, 0, 0, 0};   /* LSBFirst bit order, 32-bit scanline pad */
  rqbytes(c, bits, 8);
  rq_send(c);
  px = xc_get_image(c, pm, 50, 50, 8, 2, NULL);
  int okb = px != NULL;
  for (int i = 0; px && i < 8; i++) {
    int on0 = i == 0 || i == 7, on1 = i < 4;
    okb &= px[i] == (on0 ? 0xffffffu : 0x80u) && px[8 + i] == (on1 ? 0xffffffu : 0x80u);
  }
  CHECK("image.xybitmap", okb, "XYBitmap differs");
  free(px);
  CHECK("draw.no_errors", no_errors(c), "errors");

  /* scenes compared with the reference server pixel for pixel */
  uint32_t pm2 = pm_create(c, 96, 96);
  struct {
    const char *name;
    int kind;
  } scenes[] = {{"draw.lines_thin", 0}, {"draw.lines_wide", 1}, {"draw.dashes", 2},  {"draw.poly_fill", 3},
                {"draw.arcs", 4},       {"draw.fill_arcs", 5},  {"draw.rects", 6},   {"draw.copyplane", 7},
                {"draw.gc_func", 8},    {"draw.tile", 9},       {"draw.stipple", 10}, {"draw.clip", 11}};
  for (size_t si = 0; si < sizeof scenes / sizeof scenes[0]; si++) {
    uint32_t g = xc_id(c);
    uint32_t v0[] = {0x000000, 0};
    xc_create_gc(c, g, pm2, 0x4 | 0x10000, v0);
    fill(c, pm2, g, 0, 0, 96, 96);
    gc_fg(c, g, 0xffffff);
    int k = scenes[si].kind;
    if (k == 0 || k == 1 || k == 2) {
      if (k >= 1) {
        rq_begin(c, 56, 0);   /* line width, style, cap, join */
        rq32(c, g);
        rq32(c, 0x10 | 0x20 | 0x40 | 0x80);
        rq32(c, k == 1 ? 7 : 1);
        rq32(c, k == 2 ? 1 : 0);   /* OnOffDash */
        rq32(c, k == 1 ? 2 : 1);   /* Round / Butt */
        rq32(c, k == 1 ? 0 : 0);   /* Miter */
        rq_send(c);
      }
      if (k == 2) {
        rq_begin(c, 58, 0);   /* SetDashes */
        rq32(c, g);
        rq16(c, 1);
        rq16(c, 3);
        rq8(c, 5);
        rq8(c, 2);
        rq8(c, 3);
        rq_send(c);
      }
      static const int pts[][2] = {{5, 5}, {90, 20}, {40, 90}, {10, 60}, {80, 80}, {85, 10}, {50, 50}};
      rq_begin(c, 65, 0);
      rq32(c, pm2);
      rq32(c, g);
      for (int i = 0; i < 7; i++) {
        rq16(c, (uint32_t)pts[i][0]);
        rq16(c, (uint32_t)pts[i][1]);
      }
      rq_send(c);
      rq_begin(c, 66, 0);   /* PolySegment */
      rq32(c, pm2);
      rq32(c, g);
      static const int seg[][4] = {{2, 90, 30, 70}, {60, 3, 61, 40}, {70, 70, 95, 72}, {20, 20, 20, 20}};
      for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
          rq16(c, (uint32_t)seg[i][j]);
      rq_send(c);
    } else if (k == 3) {
      static const int poly[][2] = {{10, 10}, {80, 15}, {20, 80}, {85, 70}, {50, 5}, {5, 50}};
      for (int rule = 0; rule < 2; rule++) {
        rq_begin(c, 56, 0);
        rq32(c, g);
        rq32(c, 0x4 | 0x200);
        rq32(c, rule ? 0x00ff00 : 0xff00ff);
        rq32(c, (uint32_t)rule);   /* EvenOdd, Winding */
        rq_send(c);
        rq_begin(c, 69, 0);
        rq32(c, pm2);
        rq32(c, g);
        rq8(c, 0);   /* Complex */
        rq8(c, 0);   /* CoordModeOrigin */
        rq16(c, 0);
        for (int i = 0; i < 6; i++) {
          rq16(c, (uint32_t)(poly[i][0] + rule * 3));
          rq16(c, (uint32_t)(poly[i][1] + rule * 2));
        }
        rq_send(c);
      }
    } else if (k == 4 || k == 5) {
      rq_begin(c, k == 4 ? 68 : 71, 0);
      rq32(c, pm2);
      rq32(c, g);
      static const int arcs[][6] = {{5, 5, 40, 30, 0, 360 * 64},  {50, 5, 40, 40, 30 * 64, 200 * 64},
                                    {5, 50, 30, 40, 90 * 64, -135 * 64}, {50, 50, 41, 21, 0, 90 * 64},
                                    {60, 60, 1, 1, 0, 360 * 64}};
      for (int i = 0; i < 5; i++) {
        rq16(c, (uint32_t)arcs[i][0]);
        rq16(c, (uint32_t)arcs[i][1]);
        rq16(c, (uint32_t)arcs[i][2]);
        rq16(c, (uint32_t)arcs[i][3]);
        rq16(c, (uint32_t)arcs[i][4]);
        rq16(c, (uint32_t)arcs[i][5]);
      }
      rq_send(c);
    } else if (k == 6) {
      rq_begin(c, 67, 0);   /* PolyRectangle */
      rq32(c, pm2);
      rq32(c, g);
      static const int rr[][4] = {{5, 5, 30, 20}, {40, 40, 0, 0}, {50, 10, 1, 1}, {10, 60, 70, 25}};
      for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
          rq16(c, (uint32_t)rr[i][j]);
      rq_send(c);
    } else if (k == 7) {
      uint32_t bm = xc_id(c), bg = xc_id(c);
      rq_begin(c, 53, 1);
      rq32(c, bm);
      rq32(c, top);
      rq16(c, 16);
      rq16(c, 16);
      rq_send(c);
      uint32_t bv0[] = {0};
      xc_create_gc(c, bg, bm, 0x4, bv0);
      fill(c, bm, bg, 0, 0, 16, 16);
      gc_fg(c, bg, 1);
      fill(c, bm, bg, 2, 2, 6, 10);
      rq_begin(c, 56, 0);
      rq32(c, g);
      rq32(c, 0x4 | 0x8);
      rq32(c, 0xff8000);
      rq32(c, 0x0080ff);
      rq_send(c);
      rq_begin(c, 63, 0);   /* CopyPlane */
      rq32(c, bm);
      rq32(c, pm2);
      rq32(c, g);
      rq16(c, 0);
      rq16(c, 0);
      rq16(c, 20);
      rq16(c, 30);
      rq16(c, 16);
      rq16(c, 16);
      rq32(c, 1);
      rq_send(c);
      xc_simple(c, 60, bg);
      xc_simple(c, 54, bm);
    } else if (k == 8) {
      static const int fns[] = {1, 6, 7, 10, 14};   /* and, xor, or, invert, nand */
      for (int i = 0; i < 5; i++) {
        rq_begin(c, 56, 0);
        rq32(c, g);
        rq32(c, 0x1 | 0x4);
        rq32(c, 3);   /* copy */
        rq32(c, 0x336699u * (uint32_t)(i + 1));
        rq_send(c);
        fill(c, pm2, g, 5 + i * 15, 5, 30, 60);
        rq_begin(c, 56, 0);
        rq32(c, g);
        rq32(c, 0x1 | 0x2);
        rq32(c, (uint32_t)fns[i]);
        rq32(c, 0x00ffff0f);
        rq_send(c);
        fill(c, pm2, g, 0, 20 + i * 10, 96, 15);
      }
    } else if (k == 9 || k == 10) {
      uint32_t t = k == 9 ? pm_create(c, 5, 3) : xc_id(c), tg = xc_id(c);
      if (k == 10) {
        rq_begin(c, 53, 1);
        rq32(c, t);
        rq32(c, top);
        rq16(c, 5);
        rq16(c, 3);
        rq_send(c);
      }
      uint32_t z[] = {0};
      xc_create_gc(c, tg, t, 0x4, z);
      fill(c, t, tg, 0, 0, 5, 3);
      gc_fg(c, tg, k == 9 ? 0x123456 : 1);
      fill(c, t, tg, 1, 0, 2, 2);
      rq_begin(c, 56, 0);
      rq32(c, g);
      if (k == 9) {
        rq32(c, 0x100 | 0x400 | 0x1000 | 0x2000);
        rq32(c, 1);   /* FillTiled */
        rq32(c, t);
      } else {
        rq32(c, 0x4 | 0x8 | 0x100 | 0x800 | 0x1000 | 0x2000);
        rq32(c, 0xff0000);
        rq32(c, 0x0000ff);
        rq32(c, 3);   /* FillOpaqueStippled */
        rq32(c, t);
      }
      rq32(c, 3);   /* origin */
      rq32(c, 1);
      rq_send(c);
      fill(c, pm2, g, 4, 4, 80, 30);
      static const int tri[][2] = {{10, 40}, {90, 50}, {30, 90}};
      rq_begin(c, 69, 0);
      rq32(c, pm2);
      rq32(c, g);
      rq8(c, 2);   /* Convex */
      rq8(c, 0);
      rq16(c, 0);
      for (int i = 0; i < 3; i++) {
        rq16(c, (uint32_t)tri[i][0]);
        rq16(c, (uint32_t)tri[i][1]);
      }
      rq_send(c);
      xc_simple(c, 60, tg);
      xc_simple(c, 54, t);
    } else if (k == 11) {
      rq_begin(c, 59, 0);   /* SetClipRectangles Unsorted */
      rq32(c, g);
      rq16(c, 10);
      rq16(c, 5);
      static const int cr[][4] = {{0, 0, 30, 30}, {40, 20, 20, 50}};
      for (int i = 0; i < 2; i++)
        for (int j = 0; j < 4; j++)
          rq16(c, (uint32_t)cr[i][j]);
      rq_send(c);
      fill(c, pm2, g, 0, 0, 96, 96);
    }
    char nm[64];
    snprintf(nm, sizeof nm, "%s", scenes[si].name);
    ref_hash(c, nm, pm2, 96, 96);
    xc_simple(c, 60, g);
  }
  CHECK("draw.scenes_no_errors", no_errors(c), "errors");

  /* a window: drawing is clipped by its children; GetImage of a window */
  uint32_t win = xc_id(c), kid = xc_id(c);
  uint32_t wv[] = {0x101010, 0x8000};
  uint32_t kv[] = {0x00ffff};
  xc_create_window(c, win, top, 120, 10, 40, 30, 0, 1, 0x2 | 0x800, wv);
  xc_create_window(c, kid, win, 10, 10, 10, 10, 0, 1, 0x2, kv);
  name_window(win, "dw");
  xc_simple(c, 8, kid);
  xc_simple(c, 8, win);
  xc_sync(c);
  uint32_t wg = xc_id(c);
  uint32_t wgv[] = {0xff00ff};
  xc_create_gc(c, wg, win, 0x4, wgv);
  fill(c, win, wg, 5, 5, 30, 20);
  px = xc_get_image(c, win, 0, 0, 40, 30, NULL);
  int okw = px && px[0] == 0x101010 && px[5 * 40 + 5] == 0xff00ff && px[12 * 40 + 12] == 0x00ffff &&
            px[24 * 40 + 34] == 0xff00ff && px[25 * 40 + 35] == 0x101010;
  CHECK("image.window_clip", okw, "window pixels wrong (%06x %06x %06x)", px ? px[0] : 0, px ? px[5 * 40 + 5] : 0,
        px ? px[12 * 40 + 12] : 0);
  free(px);
  uint16_t s;
  px = xc_get_image(c, win, 30, 20, 20, 20, &s);
  CHECK("image.window_bounds", !px && expect_error(c, s, 8, 0xffffffffu, 73), "no BadMatch outside the window");
  free(px);
  /* CopyArea from a partly outside source: GraphicsExpose */
  rq_begin(c, 56, 0);
  rq32(c, wg);
  rq32(c, 0x10000);
  rq32(c, 1);
  rq_send(c);
  xc_drop_events(c);
  rq_begin(c, 62, 0);
  rq32(c, win);
  rq32(c, win);
  rq32(c, wg);
  rq16(c, 30);
  rq16(c, 0);
  rq16(c, 0);
  rq16(c, 0);
  rq16(c, 20);
  rq16(c, 10);
  rq_send(c);
  rq_begin(c, 62, 0);
  rq32(c, win);
  rq32(c, win);
  rq32(c, wg);
  rq16(c, 0);
  rq16(c, 0);
  rq16(c, 1);
  rq16(c, 1);
  rq16(c, 5);
  rq16(c, 5);
  rq_send(c);
  trace(c, "event.graphics_expose");
  xc_simple(c, 4, win);
  xc_simple(c, 60, gc);
  xc_simple(c, 60, wg);
  xc_simple(c, 54, pm);
  xc_simple(c, 54, pm2);
  CHECK("draw.cleanup", no_errors(c), "errors");
  xc_drop_events(c);
}

/* ---- extensions ---- */
static int query_ext(xc *c, const char *name, int *major) {
  rq_begin(c, 98, 0);
  rq16(c, (uint32_t)strlen(name));
  rq16(c, 0);
  rqbytes(c, name, strlen(name));
  unsigned char *r = xc_reply(c, rq_send(c));
  int present = r && r[8];
  if (major)
    *major = r ? r[9] : 0;
  free(r);
  return present;
}

static void t_extensions(xc *c) {
  int big, xcm;
  CHECK("ext.bigreq", query_ext(c, "BIG-REQUESTS", &big), "missing");
  CHECK("ext.xcmisc", query_ext(c, "XC-MISC", &xcm), "missing");
  CHECK("ext.absent", !query_ext(c, "BX-NO-SUCH-EXTENSION", NULL), "present");
  rq_begin(c, (uint8_t)xcm, 1);   /* GetXIDRange */
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("ext.xcmisc_range", r && (x32(c, r + 8) & ~c->mask) == c->base && x32(c, r + 12) > 0, "bad range");
  free(r);
  rq_begin(c, (uint8_t)big, 0);   /* BigReqEnable */
  r = xc_reply(c, rq_send(c));
  c->big_max = r ? x32(c, r + 8) : 0;
  CHECK("ext.bigreq_enable", c->big_max > 65535, "max %u", c->big_max);
  free(r);
  /* a 600x500 PutImage needs the long form */
  int W = 600, H = 500;
  uint32_t pm = pm_create(c, W, H), gc = xc_id(c);
  xc_create_gc(c, gc, pm, 0, NULL);
  rq_begin(c, 72, 2);
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, (uint32_t)W);
  rq16(c, (uint32_t)H);
  rq16(c, 0);
  rq16(c, 0);
  rq8(c, 0);
  rq8(c, 24);
  rq16(c, 0);
  rq_grow(c, (size_t)W * H * 4);
  uint32_t h0 = 2166136261u;
  for (int i = 0; i < W * H; i++) {
    uint32_t v = (uint32_t)(i * 2654435761u) >> 8;
    unsigned char *b = c->rq + c->rqlen + (size_t)i * 4;
    if (c->image_order) {
      b[0] = 0;
      b[1] = (unsigned char)(v >> 16);
      b[2] = (unsigned char)(v >> 8);
      b[3] = (unsigned char)v;
    } else {
      b[0] = (unsigned char)v;
      b[1] = (unsigned char)(v >> 8);
      b[2] = (unsigned char)(v >> 16);
      b[3] = 0;
    }
  }
  c->rqlen += (size_t)W * H * 4;
  uint16_t s = rq_send(c);
  CHECK("ext.bigreq_putimage", !expect_error(c, s, 16, 0xffffffffu, 72) && no_errors(c), "error");
  uint32_t *px = xc_get_image(c, pm, 0, 0, W, H, NULL);
  int ok = px != NULL;
  for (int i = 0; px && i < W * H; i++)
    if (px[i] != ((uint32_t)(i * 2654435761u) >> 8)) {
      ok = 0;
      break;
    }
  (void)h0;
  CHECK("ext.bigreq_getimage", ok, "pixels differ");
  free(px);
  xc_simple(c, 54, pm);
  xc_simple(c, 60, gc);
  xc_sync(c);
}

/* ---- keyboard, colours, fonts, misc ---- */
static void t_misc(xc *c) {
  rq_begin(c, 101, 0);   /* GetKeyboardMapping */
  rq8(c, 8);
  rq8(c, 248);
  rq16(c, 0);
  unsigned char *r = xc_reply(c, rq_send(c));
  int per = r ? r[1] : 0;
#define KS(kc, col) (r ? x32(c, r + 32 + ((size_t)((kc) - 8) * per + (col)) * 4) : 0)
  CHECK("keymap.size", r && per >= 2 && x32(c, r + 4) == (uint32_t)(248 * per), "per %d", per);
  CHECK("keymap.letters", KS(38, 0) == 'a' && KS(38, 1) == 'A' && KS(52, 0) == 'z', "38: %x %x", KS(38, 0), KS(38, 1));
  CHECK("keymap.special", KS(9, 0) == 0xff1b && KS(36, 0) == 0xff0d && KS(50, 0) == 0xffe1 && KS(22, 0) == 0xff08 &&
                              KS(111, 0) == 0xff52 && KS(119, 0) == 0xffff && KS(67, 0) == 0xffbe,
        "special keys wrong");
  CHECK("keymap.digits", KS(10, 0) == '1' && KS(19, 0) == '0', "digits wrong");
  free(r);
#undef KS
  rq_begin(c, 119, 0);   /* GetModifierMapping */
  r = xc_reply(c, rq_send(c));
  int kpm = r ? r[1] : 0, shift = 0, ctrl = 0;
  for (int i = 0; r && i < kpm; i++) {
    shift |= r[32 + i] == 50;
    ctrl |= r[32 + 2 * kpm + i] == 37;
  }
  CHECK("modmap", r && shift && ctrl, "Shift/Control keycodes missing");
  free(r);
  rq_begin(c, 84, 0);   /* AllocColor */
  rq32(c, c->cmap);
  rq16(c, 65535);
  rq16(c, 0x8000);
  rq16(c, 0);
  rq16(c, 0);
  r = xc_reply(c, rq_send(c));
  CHECK("color.alloc", r && x32(c, r + 16) == 0xff8000 && x16(c, r + 8) == 65535 && x16(c, r + 10) == 0x8080,
        "pixel %x", r ? x32(c, r + 16) : 0);
  free(r);
  rq_begin(c, 85, 0);   /* AllocNamedColor */
  rq32(c, c->cmap);
  rq16(c, 9);
  rq16(c, 0);
  rqbytes(c, "Navy Blue", 9);
  r = xc_reply(c, rq_send(c));
  CHECK("color.named", r && x32(c, r + 8) == 0x000080 && x16(c, r + 16) == 0x8080, "pixel %x",
        r ? x32(c, r + 8) : 0);
  free(r);
  rq_begin(c, 92, 0);   /* LookupColor */
  rq32(c, c->cmap);
  rq16(c, 13);
  rq16(c, 0);
  rqbytes(c, "no such color", 13);
  uint16_t s = rq_send(c);
  CHECK("color.badname", expect_error(c, s, 15, 0xffffffffu, 92), "no BadName");
  static const char *cn[] = {"red", "gray50", "DarkSlateGray", "lightgoldenrodyellow", "#123", "#a1b2c3", "grey",
                             "AntiqueWhite1", "yellow4", "SeaGreen2", "light slate blue", "violetred", "web green",
                             "snow5", "gray101"};
  for (int i = 0; i < 15; i++) {
    rq_begin(c, 92, 0);
    rq32(c, c->cmap);
    rq16(c, (uint32_t)strlen(cn[i]));
    rq16(c, 0);
    rqbytes(c, cn[i], strlen(cn[i]));
    r = xc_reply(c, rq_send(c));
    printf("REF color.%s %04x%04x%04x\n", cn[i], r ? x16(c, r + 8) : 0, r ? x16(c, r + 10) : 0, r ? x16(c, r + 12) : 0);
    free(r);
    xc_take_error(c, 0, NULL);
  }
  rq_begin(c, 91, 0);   /* QueryColors */
  rq32(c, c->cmap);
  rq32(c, 0x123456);
  r = xc_reply(c, rq_send(c));
  CHECK("color.query", r && x16(c, r + 32) == 0x1212 && x16(c, r + 34) == 0x3434 && x16(c, r + 36) == 0x5656,
        "bad QueryColors");
  free(r);
  /* the cursor font and a glyph cursor */
  uint32_t font = xc_id(c), cur = xc_id(c);
  rq_begin(c, 45, 0);
  rq32(c, font);
  rq16(c, 6);
  rq16(c, 0);
  rqbytes(c, "cursor", 6);
  rq_send(c);
  rq_begin(c, 94, 0);
  rq32(c, cur);
  rq32(c, font);
  rq32(c, font);
  rq16(c, 68);
  rq16(c, 69);
  rq16(c, 0);
  rq16(c, 0);
  rq16(c, 0);
  rq16(c, 65535);
  rq16(c, 65535);
  rq16(c, 65535);
  rq_send(c);
  rq_begin(c, 2, 0);
  rq32(c, top);
  rq32(c, 0x4000);
  rq32(c, cur);
  rq_send(c);
  CHECK("cursor.glyph", no_errors(c), "errors");
  xc_simple(c, 95, cur);
  xc_simple(c, 46, font);
  CHECK("cursor.free", no_errors(c), "errors");
  /* focus and pointer */
  rq_begin(c, 42, 1);   /* SetInputFocus PointerRoot, revert PointerRoot */
  rq32(c, 1);
  rq32(c, 0);
  rq_send(c);
  rq_begin(c, 43, 0);
  r = xc_reply(c, rq_send(c));
  CHECK("focus.pointerroot", r && x32(c, r + 8) == 1, "focus %x", r ? x32(c, r + 8) : 0);
  free(r);
  rq_begin(c, 38, 0);   /* QueryPointer */
  rq32(c, c->root);
  r = xc_reply(c, rq_send(c));
  CHECK("pointer.query", r && x32(c, r + 8) == c->root && r[1] == 1, "bad QueryPointer");
  free(r);
  rq_begin(c, 36, 0);   /* GrabServer, NoOperation, UngrabServer */
  rq_send(c);
  rq_begin(c, 127, 0);
  rq_send(c);
  rq_begin(c, 37, 0);
  rq_send(c);
  CHECK("misc.grabserver", no_errors(c), "errors");
  rq_begin(c, 99, 0);   /* ListExtensions */
  r = xc_reply(c, rq_send(c));
  int found = 0;
  if (r) {
    unsigned char *p = r + 32;
    for (int i = 0; i < r[1]; i++) {
      if (p[0] == 12 && memcmp(p + 1, "BIG-REQUESTS", 12) == 0)
        found = 1;
      p += 1 + p[0];
    }
  }
  CHECK("misc.listextensions", found, "BIG-REQUESTS not listed");
  free(r);
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  int msb = argc > 1 && argv[1][0] == 'B';
  xc *c = calloc(1, sizeof *c), *d = calloc(1, sizeof *d);
  if (!c || !d || xc_open(c, msb) != 0) {
    printf("FAIL connect: cannot connect to the X display\n");
    return 1;
  }
  is_bx = strncmp(c->vendor, "BX", 2) == 0;
  printf("vendor %s (%s)\n", c->vendor, msb ? "MSBFirst" : "LSBFirst");
  if (xc_open(d, !msb) != 0) {
    printf("FAIL connect2\n");
    return 1;
  }
  /* an override-redirect top-level, so that no window manager moves it */
  top = xc_id(c);
  uint32_t tv[] = {0xeeeeee, 1, 0x8000};
  xc_create_window(c, top, c->root, 10, 10, 200, 150, 0, 1, 0x2 | 0x200 | 0x800, tv);
  name_window(top, "top");
  xc_simple(c, 8, top);
  xc_sync(c);
  xc_drop_events(c);
  t_setup(c);
  t_atoms(c);
  t_windows(c);
  t_props(c);
  t_selections(c, d);
  t_draw(c);
  t_extensions(c);
  t_misc(c);
  printf("proto: %d passed, %d failed\n", npass, nfail);
  /* the connection stays open: exit must not hang */
  return nfail ? 1 : 0;
}
