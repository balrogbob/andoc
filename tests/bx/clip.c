/* clip.c - checks of BX's clipboard bridge and drops: clip.exe [l|B]
 *
 * The X side is this program's client; the Windows side is another thread of
 * it, using the clipboard and OLE as any Windows program does. BX only. */
#include <pthread.h>
#include "xproto.h"

typedef void *H;
int __stdcall OpenClipboard(H);
int __stdcall CloseClipboard(void);
int __stdcall EmptyClipboard(void);
H __stdcall SetClipboardData(unsigned, H);
H __stdcall GetClipboardData(unsigned);
int __stdcall IsClipboardFormatAvailable(unsigned);
unsigned __stdcall RegisterClipboardFormatA(const char *);
H __stdcall GlobalAlloc(unsigned, size_t);
void *__stdcall GlobalLock(H);
int __stdcall GlobalUnlock(H);
size_t __stdcall GlobalSize(H);
H __stdcall LoadLibraryA(const char *);
void *__stdcall GetProcAddress(H, const char *);
int __stdcall SetCursorPos(int, int);
void __stdcall mouse_event(unsigned, unsigned, unsigned, unsigned, unsigned long long);
void __stdcall Sleep(unsigned);
H __stdcall CreateWindowExA(unsigned, const char *, const char *, unsigned, int, int, int, int, H, H, H, void *);
int __stdcall DestroyWindow(H);
int __stdcall SetForegroundWindow(H);

static int npass, nfail;
#define CHECK(name, cond, ...)                 \
  do {                                         \
    if (cond) {                                \
      npass++;                                 \
    } else {                                   \
      nfail++;                                 \
      printf("FAIL %s: ", name);               \
      printf(__VA_ARGS__);                     \
      printf("\n");                            \
    }                                          \
  } while (0)

/* a 3x2 palette PNG with interlacing and transparency, and its pixels */
static const uint32_t img[6] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0x00000000, 0xffffffff, 0xff102030};

typedef struct buf {
  unsigned char *d;
  size_t n;
  uint32_t type;
  int format;
} buf;

static xc *c;
static uint32_t win, CLIPBOARD, UTF8, TARGETS, INCR, PROP;

static uint32_t at(const char *n) { return xc_intern(c, n, 0); }

/* ---- the Windows side ---- */

static void w_open(void) {
  for (int i = 0; i < 200 && !OpenClipboard(NULL); i++)
    Sleep(10);
}
static H global(const void *d, size_t n) {
  H g = GlobalAlloc(2, n);
  memcpy(GlobalLock(g), d, n);
  GlobalUnlock(g);
  return g;
}
static buf w_get(unsigned fmt) {
  buf b = {NULL, 0, 0, 0};
  w_open();
  H g = GetClipboardData(fmt);
  void *p = g ? GlobalLock(g) : NULL;
  if (p) {
    b.n = GlobalSize(g);
    b.d = malloc(b.n + 2);
    memcpy(b.d, p, b.n);
    b.d[b.n] = b.d[b.n + 1] = 0;
    GlobalUnlock(g);
  }
  CloseClipboard();
  return b;
}

/* ---- an X owner that serves requests until told otherwise ---- */

typedef struct item {
  const char *target;
  const char *type;
  const void *d;
  size_t n;
  int incr;
} item;
static item items[8];
static int nitems, served_targets;
static struct { uint32_t win, prop, type; const unsigned char *d; size_t n, at; int on; } out;

static uint32_t bx_get32(const unsigned char *p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}
static void send_event(uint32_t w, const unsigned char ev[32]) {
  rq_begin(c, 25, 0);
  rq32(c, w);
  rq32(c, 0);
  rq8(c, ev[0]);
  rq8(c, ev[1]);
  rq16(c, 0);
  for (int i = 1; i < 8; i++)
    rq32(c, bx_get32(ev + 4 * i));
  rq_send(c);
}

static void serve_one(void) {
  unsigned char ev[32], r[32];
  if (xc_event(c, 30, ev, 10)) {
    uint32_t w = x32(c, ev + 12), target = x32(c, ev + 20), prop = x32(c, ev + 24);
    int ok = 0;
    if (target == TARGETS) {
      uint32_t v[9] = {TARGETS};
      for (int i = 0; i < nitems; i++)
        v[1 + i] = at(items[i].target);
      xc_change_property(c, 0, w, prop, 4, 32, v, (uint32_t)nitems + 1);
      served_targets++;
      ok = 1;
    }
    for (int i = 0; i < nitems && !ok; i++)
      if (at(items[i].target) == target) {
        uint32_t ty = at(items[i].type);
        if (items[i].incr) {
          uint32_t m = 0x400000, n = (uint32_t)items[i].n;
          rq_begin(c, 2, 0);   /* select PropertyChange on the requestor */
          rq32(c, w);
          rq32(c, 0x800);
          rq32(c, m);
          rq_send(c);
          xc_change_property(c, 0, w, prop, INCR, 32, &n, 1);
          out.win = w;
          out.prop = prop;
          out.type = ty;
          out.d = items[i].d;
          out.n = items[i].n;
          out.at = 0;
          out.on = 1;
        } else {
          xc_change_property(c, 0, w, prop, ty, 8, items[i].d, (uint32_t)items[i].n);
        }
        ok = 1;
      }
    memset(r, 0, sizeof r);
    r[0] = 31;
    uint32_t f[7] = {0, x32(c, ev + 4), w, x32(c, ev + 16), target, ok ? prop : 0, 0};
    for (int i = 1; i < 7; i++)
      memcpy(r + 4 * i, &f[i], 4);
    send_event(w, r);
  }
  while (out.on && xc_event(c, 28, ev, 0))
    if (x32(c, ev + 4) == out.win && x32(c, ev + 8) == out.prop && ev[16] == 1) {
      size_t n = out.n - out.at < 100000 ? out.n - out.at : 100000;
      xc_change_property(c, 0, out.win, out.prop, out.type, 8, out.d + out.at, (uint32_t)n);
      out.at += n;
      if (!n)
        out.on = 0;
    }
  xc_sync(c);
}

typedef struct wjob {
  void (*fn)(void *);
  void *arg;
  volatile int done;
} wjob;
static void *wjob_main(void *p) {
  wjob *j = p;
  j->fn(j->arg);
  j->done = 1;
  return NULL;
}
/* runs fn on another thread while the X client goes on answering */
static void meanwhile(void (*fn)(void *), void *arg) {
  wjob j = {fn, arg, 0};
  pthread_t t;
  pthread_create(&t, NULL, wjob_main, &j);
  while (!j.done)
    serve_one();
  pthread_join(t, NULL);
}
static void own(uint32_t sel, int serve_ms) {
  rq_begin(c, 22, 0);
  rq32(c, win);
  rq32(c, sel);
  rq32(c, 0);
  rq_send(c);
  xc_sync(c);
  double t = xc_now();
  while (xc_now() - t < serve_ms / 1000.0)
    serve_one();
}

struct wget {
  unsigned fmt;
  buf b;
};
static void wget_fn(void *p) {
  struct wget *g = p;
  g->b = w_get(g->fmt);
}
static buf fetch_w(unsigned fmt) {
  struct wget g = {fmt, {NULL, 0, 0, 0}};
  meanwhile(wget_fn, &g);
  return g.b;
}

/* ---- the X side of a paste ---- */

static buf get_prop(uint32_t w, uint32_t prop, int del) {
  buf b = {NULL, 0, 0, 0};
  rq_begin(c, 20, (uint8_t)del);
  rq32(c, w);
  rq32(c, prop);
  rq32(c, 0);
  rq32(c, 0);
  rq32(c, 1 << 26);
  unsigned char *r = xc_reply(c, rq_send(c));
  if (!r)
    return b;
  b.format = r[1];
  b.type = x32(c, r + 8);
  b.n = (size_t)x32(c, r + 16) * (b.format ? (size_t)b.format / 8 : 1);
  b.d = malloc(b.n + 1);
  memcpy(b.d, r + 32, b.n);
  b.d[b.n] = 0;
  free(r);
  return b;
}
static int pieces;
static buf convert(uint32_t sel, uint32_t target) {
  buf b = {NULL, 0, 0, 0};
  unsigned char ev[32];
  xc_drop_events(c);
  rq_begin(c, 24, 0);
  rq32(c, win);
  rq32(c, sel);
  rq32(c, target);
  rq32(c, PROP);
  rq32(c, 0);
  rq_send(c);
  pieces = 0;
  if (!xc_event(c, 31, ev, 5000) || !x32(c, ev + 20))
    return b;
  xc_drop_events(c);
  b = get_prop(win, PROP, 1);
  if (b.type != INCR)
    return b;
  b.n = 0;
  for (;;) {
    int got = 0;
    while (xc_event(c, 28, ev, 5000))
      if (x32(c, ev + 8) == PROP && ev[16] == 0) {
        got = 1;
        break;
      }
    if (!got)
      break;
    buf p = get_prop(win, PROP, 1);
    if (!p.n)
      break;
    b.d = realloc(b.d, b.n + p.n + 1);
    memcpy(b.d + b.n, p.d, p.n);
    b.n += p.n;
    b.d[b.n] = 0;
    b.type = p.type;
    free(p.d);
    pieces++;
  }
  return b;
}
static int same(buf b, const char *s) { return b.d && b.n == strlen(s) && !memcmp(b.d, s, b.n); }
static int has(buf b, uint32_t a) {
  for (size_t i = 0; i + 4 <= b.n; i += 4)
    if (x32(c, b.d + i) == a)
      return 1;
  return 0;
}

/* ---- Windows to X ---- */

static char *big;
static size_t nbig = 3000001;

static void t_from_windows(void) {
  static const char html[] = "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:0000000175\r\nStartFragment:0000000139\r\n"
                             "EndFragment:0000000143\r\n<html><body>\r\n<!--StartFragment--><b>\303\274</b><!--EndFragment--></body></html>";
  char h2[400];
  const char *f = strstr(html, "<b>"), *e = strstr(html, "<!--End");
  snprintf(h2, sizeof h2, "Version:0.9\r\nStartHTML:%010d\r\nEndHTML:%010d\r\nStartFragment:%010d\r\nEndFragment:%010d\r\n%s",
           105, (int)strlen(html), (int)(f - html), (int)(e - html), strstr(html, "<html>"));
  static const uint16_t files[] = u"C:\\a b\\\u00fc%.txt\0\\\\srv\\share\\x\0";
  unsigned char drop[20 + sizeof files];
  memset(drop, 0, sizeof drop);
  drop[0] = 20;
  drop[16] = 1;
  memcpy(drop + 20, files, sizeof files);
  /* a bottom-up 24-bit DIB, 3x2 */
  unsigned char dib[40 + 24];
  memset(dib, 0, sizeof dib);
  dib[0] = 40;
  dib[4] = 3;
  dib[8] = 2;
  dib[12] = 1;
  dib[14] = 24;
  for (int y = 0; y < 2; y++)
    for (int x = 0; x < 3; x++)
      for (int k = 0; k < 3; k++)
        dib[40 + (1 - y) * 12 + x * 3 + k] = (unsigned char)(img[y * 3 + x] >> (8 * k));
  w_open();
  EmptyClipboard();
  SetClipboardData(13, global(u"a\r\n\u20ac\0", 12));
  SetClipboardData(RegisterClipboardFormatA("HTML Format"), global(h2, strlen(h2) + 1));
  SetClipboardData(15, global(drop, sizeof drop));
  SetClipboardData(8, global(dib, sizeof dib));
  CloseClipboard();

  unsigned char *r = xc_reply(c, xc_simple(c, 23, CLIPBOARD));
  CHECK("win.owner", r && x32(c, r + 8), "GetSelectionOwner says None");
  free(r);
  buf b = convert(CLIPBOARD, TARGETS);
  CHECK("win.targets", b.type == 4 && b.format == 32 && has(b, UTF8) && has(b, at("text/html")) && has(b, at("text/uri-list")) &&
                           has(b, at("image/png")) && has(b, at("image/bmp")) && has(b, at("MULTIPLE")), "%zu bytes", b.n);
  b = convert(CLIPBOARD, UTF8);
  CHECK("win.text", same(b, "a\n\342\202\254") && b.type == UTF8, "[%s]", b.d ? (char *)b.d : "");
  b = convert(CLIPBOARD, at("text/html"));
  CHECK("win.html", b.d && strstr((char *)b.d, "charset=utf-8") && !strcmp(strchr((char *)b.d, '>') + 1, "<b>\303\274</b>"), "[%s]",
        b.d ? (char *)b.d : "");
  b = convert(CLIPBOARD, at("text/uri-list"));
  CHECK("win.files", same(b, "file:///c/a%20b/%C3%BC%25.txt\r\nfile://srv/share/x\r\n"), "[%s]", b.d ? (char *)b.d : "");
  b = convert(CLIPBOARD, at("x-special/gnome-copied-files"));
  CHECK("win.gnome_files", same(b, "copy\nfile:///c/a%20b/%C3%BC%25.txt\nfile://srv/share/x"), "[%s]", b.d ? (char *)b.d : "");
  b = convert(CLIPBOARD, at("image/bmp"));
  CHECK("win.bmp", b.n == 14 + sizeof dib && b.d[0] == 'B' && b.d[10] == 54 && !memcmp(b.d + 14 + 40, dib + 40, 24), "%zu bytes", b.n);
  b = convert(CLIPBOARD, at("image/png"));
  CHECK("win.png", b.n > 60 && !memcmp(b.d + 1, "PNG", 3) && b.d[19] == 3 && b.d[23] == 2, "%zu bytes", b.n);
  if (b.n && getenv("BX_DUMP")) {
    char p[300];
    snprintf(p, sizeof p, "%s/clip.png", getenv("BX_DUMP"));
    FILE *o = fopen(p, "wb");
    if (o) {
      fwrite(b.d, 1, b.n, o);
      fclose(o);
    }
  }
  b = convert(CLIPBOARD, at("TIMESTAMP"));
  CHECK("win.timestamp", b.n == 4 && b.type == 19 && x32(c, b.d), "%zu bytes", b.n);
  b = convert(CLIPBOARD, at("no/such-type"));
  CHECK("win.refused", !b.d, "converted");
  /* MULTIPLE: two that work and one that does not */
  uint32_t pairs[6] = {UTF8, at("BX_M1"), at("no/such-type"), at("BX_M2"), TARGETS, at("BX_M3")};
  xc_change_property(c, 0, win, PROP, at("ATOM_PAIR"), 32, pairs, 6);
  b = convert(CLIPBOARD, at("MULTIPLE"));
  buf m1 = get_prop(win, at("BX_M1"), 1), m3 = get_prop(win, at("BX_M3"), 1);
  CHECK("win.multiple", b.n == 24 && x32(c, b.d + 4) && !x32(c, b.d + 12) && x32(c, b.d + 20) && same(m1, "a\n\342\202\254") &&
                            has(m3, UTF8), "%zu bytes", b.n);
  /* large text comes in pieces */
  uint16_t *w = malloc((nbig + 1) * 2);
  for (size_t i = 0; i < nbig; i++)
    w[i] = (uint8_t)big[i];
  w[nbig] = 0;
  w_open();
  EmptyClipboard();
  SetClipboardData(13, global(w, (nbig + 1) * 2));
  CloseClipboard();
  free(w);
  b = convert(CLIPBOARD, UTF8);
  CHECK("win.incr", pieces > 1 && b.n == nbig && !memcmp(b.d, big, nbig), "%d pieces, %zu bytes", pieces, b.n);
}

/* ---- X to Windows ---- */

static int wide_is(buf b, const char *s) {
  size_t n = strlen(s);
  if (!b.d || b.n < 2 * n + 2)
    return 0;
  for (size_t i = 0; i <= n; i++)
    if (((uint16_t *)b.d)[i] != (uint8_t)s[i])
      return 0;
  return 1;
}

static void t_to_windows(void) {
  static const unsigned char png[] = {
#include "clip_png.h"
  };
  static const char uris[] = "# comment\r\nfile:///c/a%20b/x.txt\r\nhttp://example.com/\r\nfile://localhost/d/y\r\n";
  item v[] = {{"UTF8_STRING", "UTF8_STRING", "one\ntwo", 7, 0},
              {"text/html", "text/html", "<i>hi</i>", 9, 0},
              {"text/uri-list", "text/uri-list", uris, sizeof uris - 1, 0},
              {"image/png", "image/png", png, sizeof png, 0}};
  memcpy(items, v, sizeof v);
  nitems = 4;
  own(CLIPBOARD, 400);
  CHECK("x.targets_asked", served_targets == 1, "%d times", served_targets);
  buf b = fetch_w(13);
  CHECK("x.text", wide_is(b, "one\r\ntwo"), "%zu bytes", b.n);
  b = fetch_w(RegisterClipboardFormatA("HTML Format"));
  const char *h = b.d ? (char *)b.d : "";
  const char *sf = strstr(h, "StartFragment:"), *ef = strstr(h, "EndFragment:");
  CHECK("x.html", sf && ef && atoi(ef + 12) - atoi(sf + 14) == 9 && !memcmp(h + atoi(sf + 14), "<i>hi</i>", 9), "[%s]", h);
  b = fetch_w(15);
  CHECK("x.files", b.n > 20 && b.d[16] && !memcmp(b.d + 20, u"C:\\a b\\x.txt\0D:\\y\0", 38), "%zu bytes", b.n);
  b = fetch_w(RegisterClipboardFormatA("PNG"));
  CHECK("x.png", b.n >= sizeof png && !memcmp(b.d, png, sizeof png), "%zu bytes", b.n);
  b = fetch_w(17);
  int ok = b.n >= 124 + 24 && b.d[4] == 3 && b.d[8] == 2;
  for (int i = 0; ok && i < 6; i++) {
    uint32_t p = bx_get32(b.d + 124 + ((1 - i / 3) * 3 + i % 3) * 4);
    if (p >> 24 != img[i] >> 24 || (p >> 24 && p != img[i])) {
      printf("pixel %d is %08x\n", i, p);
      ok = 0;
    }
  }
  CHECK("x.dibv5", ok, "%zu bytes", b.n);
  /* large text by INCR */
  nitems = 1;
  items[0].d = big;
  items[0].n = nbig;
  items[0].incr = 1;
  own(CLIPBOARD, 1500);
  b = fetch_w(13);
  CHECK("x.incr", wide_is(b, big), "%zu bytes", b.n);
  /* an owner that gives it up clears the clipboard */
  uint32_t w = win;
  win = 0;
  own(CLIPBOARD, 50);
  win = w;
  CHECK("x.cleared", !IsClipboardFormatAvailable(13), "text left");
  /* another client: SAVE_TARGETS, then it goes; everything stays */
  items[0].d = "kept";
  items[0].n = 4;
  items[0].incr = 0;
  items[1] = v[3];
  nitems = 2;
  xc *first = c, *second = calloc(1, sizeof *second);
  if (xc_open(second, first->msb) == 0) {
    c = second;
    uint32_t vals[1] = {0x400000};
    win = xc_id(c);
    xc_create_window(c, win, c->root, 0, 0, 1, 1, 0, 2, 0x800, vals);
    own(CLIPBOARD, 400);
    uint32_t manager = at("CLIPBOARD_MANAGER"), targets = at("SAVE_TARGETS");
    rq_begin(c, 24, 0);
    rq32(c, win);
    rq32(c, manager);
    rq32(c, targets);
    rq32(c, PROP);
    rq32(c, 0);
    rq_send(c);
    unsigned char ev[32];
    int saved = 0;
    for (int i = 0; i < 200 && !saved; i++) {
      serve_one();
      saved = xc_event(c, 31, ev, 0);
    }
    CHECK("x.save_targets", saved && x32(c, ev + 20) == PROP, "no answer");
    close(c->fd);
    c = first;
    win = w;
    usleep(200000);
    xc_sync(c);
    nitems = 0;
    b = fetch_w(13);
    CHECK("x.kept.text", wide_is(b, "kept"), "%zu bytes", b.n);
    b = fetch_w(RegisterClipboardFormatA("PNG"));
    CHECK("x.kept.png", b.n >= sizeof png && !memcmp(b.d, png, sizeof png), "%zu bytes", b.n);
    b = convert(CLIPBOARD, UTF8);
    CHECK("x.kept.x", same(b, "kept"), "%zu bytes", b.n);
  }
  /* a Windows program takes it: SelectionClear */
  items[0] = v[0];
  nitems = 1;
  own(CLIPBOARD, 300);
  xc_drop_events(c);
  w_open();
  EmptyClipboard();
  SetClipboardData(13, global(u"w", 4));
  CloseClipboard();
  unsigned char ev[32];
  CHECK("x.clear_event", xc_event(c, 29, ev, 2000), "no SelectionClear");
}

/* ---- OLE drops ---- */

typedef struct { uint16_t cf; void *dev; unsigned aspect; int index; unsigned tymed; } fmtetc;
typedef struct { unsigned tymed; H g; void *unk; } medium;
typedef struct obj { const void *const *v; } obj;
static int __stdcall o_query(obj *o, const unsigned *iid, void **out) {
  /* IUnknown, IDropSource 121, IDataObject 10e */
  *out = iid[0] == 0 || iid[0] == 0x121 || iid[0] == 0x10e ? o : NULL;
  return *out ? 0 : (int)0x80004002;
}
static unsigned __stdcall o_ref(obj *o) { (void)o; return 1; }
static H file_drop(void) {
  unsigned char d[20 + 2 * 12];
  memset(d, 0, sizeof d);
  d[0] = 20;
  d[16] = 1;
  memcpy(d + 20, u"C:\\drop.txt\0", 24);
  return global(d, sizeof d);
}
static int fmt_ok(const fmtetc *f) { return (f->cf == 15 || f->cf == 13) && (f->tymed & 1); }
static int __stdcall d_get(obj *o, fmtetc *f, medium *m) {
  (void)o;
  if (!fmt_ok(f))
    return (int)0x80040064;
  m->tymed = 1;
  m->g = f->cf == 15 ? file_drop() : global(u"dropped", 16);
  m->unk = NULL;
  return 0;
}
static int __stdcall d_getinto(obj *o, fmtetc *f, medium *m) { (void)o; (void)f; (void)m; return (int)0x80004001; }
static int __stdcall d_has(obj *o, fmtetc *f) { (void)o; return fmt_ok(f) ? 0 : (int)0x80040064; }
static int __stdcall d_no3(obj *o, void *a, void *b) { (void)o; (void)a; (void)b; return (int)0x80004001; }
static int __stdcall d_no4(obj *o, void *a, void *b, int e) { (void)o; (void)a; (void)b; (void)e; return (int)0x80004001; }
static int __stdcall d_advise(obj *o, void *a, unsigned b, void *e, void *f) { (void)o; (void)a; (void)b; (void)e; (void)f; return (int)0x80040003; }
static int __stdcall d_enum(obj *o, unsigned dir, void **out) {
  (void)o;
  static fmtetc f[2] = {{15, NULL, 1, -1, 1}, {13, NULL, 1, -1, 1}};
  int(__stdcall *mk)(unsigned, const fmtetc *, void **) = GetProcAddress(LoadLibraryA("shell32.dll"), "SHCreateStdEnumFmtEtc");
  return dir == 1 && mk ? mk(2, f, out) : (int)0x80004001;
}
static volatile int let_go;
static int __stdcall s_continue(obj *o, int esc, unsigned keys) {
  (void)o;
  (void)keys;
  return esc ? 0x40101 : let_go ? 0x40100 : 0;   /* cancel, drop */
}
static int __stdcall s_feedback(obj *o, unsigned e) { (void)o; (void)e; return 0x40102; }

static volatile unsigned drag_effect;
static volatile int drag_result;
static void *drag_main(void *arg) {
  static const void *const dv[] = {o_query, o_ref, o_ref, d_get, d_getinto, d_has, d_no3, d_no4, d_enum, d_advise, d_no3, d_no3};
  static const void *const sv[] = {o_query, o_ref, o_ref, s_continue, s_feedback};
  static obj data = {dv}, src = {sv};
  (void)arg;
  H ole = LoadLibraryA("ole32.dll");
  int(__stdcall *init)(void *) = GetProcAddress(ole, "OleInitialize");
  int(__stdcall *drag)(obj *, obj *, unsigned, unsigned *) = GetProcAddress(ole, "DoDragDrop");
  init(NULL);
  unsigned e = 0;
  drag_result = drag(&data, &src, 1 | 2 | 4, &e);
  drag_effect = e;
  return NULL;
}

/* the X window's part of XDND; returns what was dropped */
static buf dnd_run(uint32_t w, const char *want, int accept, int *npos, uint32_t *types, int *left) {
  buf res = {NULL, 0, 0, 0};
  uint32_t enter = at("XdndEnter"), pos = at("XdndPosition"), status = at("XdndStatus"), drop = at("XdndDrop"),
           leave = at("XdndLeave"), fin = at("XdndFinished"), copy = at("XdndActionCopy"), src = 0;
  pthread_t t;
  let_go = 0;
  *npos = *left = 0;
  xc_drop_events(c);
  SetCursorPos(230, 220);
  pthread_create(&t, NULL, drag_main, NULL);
  double t0 = xc_now();
  int step = 0;
  while (xc_now() - t0 < 6) {
    unsigned char ev[32], r[32];
    if (step < 20) {
      SetCursorPos(230 + 2 * step, 220 + step);
      mouse_event(1, 1, 0, 0, 0);
      step++;
    }
    if (!xc_event(c, 33, ev, 30))
      continue;
    uint32_t type = x32(c, ev + 8);
    memset(r, 0, sizeof r);
    r[0] = 33;
    r[1] = 32;
    memcpy(r + 4, &src, 4);
    memcpy(r + 12, &w, 4);
    if (type == enter) {
      src = x32(c, ev + 12);
      types[0] = x32(c, ev + 16) >> 24;
      buf l = get_prop(src, at("XdndTypeList"), 0);
      types[1] = (x32(c, ev + 16) & 1) && has(l, at(want));
    } else if (type == pos) {
      memcpy(r + 8, &status, 4);
      uint32_t a = (uint32_t)accept;
      memcpy(r + 16, &a, 4);
      memcpy(r + 28, accept ? &copy : &(uint32_t){0}, 4);
      send_event(src, r);
      types[2] = x32(c, ev + 20);
      if (++*npos >= 3 && step == 20)
        let_go = 1;
      mouse_event(1, 0, 1, 0, 0);
    } else if (type == drop) {
      res = convert(at("XdndSelection"), at(want));
      memcpy(r + 8, &fin, 4);
      uint32_t one = 1;
      memcpy(r + 16, &one, 4);
      memcpy(r + 20, &copy, 4);
      send_event(src, r);
      xc_sync(c);
      break;
    } else if (type == leave) {
      *left = 1;
      break;
    }
  }
  let_go = 1;
  mouse_event(1, 1, 1, 0, 0);
  pthread_join(t, NULL);
  return res;
}

static void t_drop(void) {
  uint32_t w = xc_id(c), v[] = {0xffffff, 0x8000};
  xc_create_window(c, w, c->root, 200, 200, 200, 150, 0, 1, 0x2 | 0x800, v);
  uint32_t mw[5] = {2, 0, 0, 0, 0}, five = 5, hints[18] = {4};
  xc_change_property(c, 0, w, at("_MOTIF_WM_HINTS"), at("_MOTIF_WM_HINTS"), 32, mw, 5);
  xc_change_property(c, 0, w, 40, 41, 32, hints, 18);
  xc_change_property(c, 0, w, at("XdndAware"), 4, 32, &five, 1);
  xc_simple(c, 8, w);
  unsigned char ev[32];
  xc_event(c, 12, ev, 2000);
  usleep(200000);
  int npos, left;
  uint32_t types[3] = {0, 0, 0};
  buf b = dnd_run(w, "text/uri-list", 1, &npos, types, &left);
  CHECK("drop.enter", types[0] == 5 && types[1], "version %u, type offered %u", types[0], types[1]);
  int px = (int)(types[2] >> 16), py = (int)(types[2] & 0xffff);
  CHECK("drop.position", npos >= 3 && px >= 230 && px < 400 && py >= 220 && py < 350, "%d positions, last %d,%d", npos, px, py);
  CHECK("drop.files", same(b, "file:///c/drop.txt\r\n"), "[%s]", b.d ? (char *)b.d : "");
  CHECK("drop.effect", drag_result == 0x40100 && drag_effect == 1, "result %x, effect %u", drag_result, drag_effect);
  b = dnd_run(w, "UTF8_STRING", 1, &npos, types, &left);
  CHECK("drop.text", same(b, "dropped"), "[%s]", b.d ? (char *)b.d : "");
  b = dnd_run(w, "UTF8_STRING", 0, &npos, types, &left);
  CHECK("drop.refused", !b.d && left && drag_effect == 0, "left %d effect %u", left, drag_effect);
  xc_simple(c, 4, w);
  xc_sync(c);
}

/* XFIXES tells X clients when a Windows program sets the clipboard */
static void t_notify(void) {
  static const char name[] = "XFIXES";
  unsigned char ev[32];
  rq_begin(c, 98, 0);
  rq16(c, sizeof name - 1);
  rq16(c, 0);
  rqbytes(c, name, sizeof name - 1);
  unsigned char *r = xc_reply(c, rq_send(c));
  if (!r || !r[8]) {
    CHECK("notify.ext", 0, "no XFIXES");
    free(r);
    return;
  }
  int op = r[9], first = r[10];
  free(r);
  rq_begin(c, op, 0);   /* QueryVersion */
  rq32(c, 4);
  rq32(c, 0);
  free(xc_reply(c, rq_send(c)));
  rq_begin(c, op, 2);   /* SelectSelectionInput: SetSelectionOwner */
  rq32(c, win);
  rq32(c, CLIPBOARD);
  rq32(c, 1);
  rq_send(c);
  xc_sync(c);
  xc_drop_events(c);
  for (int k = 0; k < 2; k++) {   /* the second time BX owns it already */
    w_open();
    EmptyClipboard();
    SetClipboardData(13, global(u"hello", 12));
    CloseClipboard();
    int got = 0;
    for (int i = 0; i < 5 && !got && xc_event(c, first, ev, 2000); i++)
      got = x32(c, ev + 8) != 0 && x32(c, ev + 12) == CLIPBOARD;
    CHECK("notify.windows", got, "no XFixesSelectionNotify with an owner (round %d)", k);
    xc_drop_events(c);
  }
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  c = calloc(1, sizeof *c);
  if (!c || xc_open(c, argc > 1 && argv[1][0] == 'B') != 0) {
    printf("FAIL connect\n");
    return 1;
  }
  uint32_t v[1] = {0x400000};
  win = xc_id(c);
  xc_create_window(c, win, c->root, 0, 0, 1, 1, 0, 2, 0x800, v);
  CLIPBOARD = at("CLIPBOARD");
  UTF8 = at("UTF8_STRING");
  TARGETS = at("TARGETS");
  INCR = at("INCR");
  PROP = at("BX_TEST_PROP");
  big = malloc(nbig + 1);
  for (size_t i = 0; i < nbig; i++)
    big[i] = (char)('a' + i * 7 % 26);
  big[nbig] = 0;
  t_from_windows();
  t_to_windows();
  t_drop();
  t_notify();
  xerr e;
  CHECK("no.errors", !xc_take_error(c, 0, &e), "error %d (request %d) left", e.code, e.major);
  printf("clip: %d passed, %d failed\n", npass, nfail);
  return nfail ? 1 : 0;
}
