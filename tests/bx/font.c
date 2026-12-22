/* font.c - core font checks for BX: font.exe [l|B]
 *
 * Fonts are rasterised from whatever is installed, so glyph shapes cannot be
 * compared with a reference server; what is checked is that everything a
 * client is told about a font (QueryFont, QueryTextExtents) is what the text
 * requests then draw, plus names, aliases and cell sizes. The checks run on
 * the reference server too where its fonts allow; REF lines must agree. */
#include "xproto.h"

static int npass, nfail, is_bx;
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

typedef struct ci { int lsb, rsb, w, asc, desc; } ci;
typedef struct finfo {
  int minc, maxc, row1, row2, defc, asc, desc, nprops, nchars, all;
  ci lo, hi;
  uint32_t *props;
  ci *c;
} finfo;

static int s16(xc *c, const unsigned char *p) { return (int16_t)x16(c, p); }
static ci rdci(xc *c, const unsigned char *p) {
  ci k = {s16(c, p), s16(c, p + 2), s16(c, p + 4), s16(c, p + 6), s16(c, p + 8)};
  return k;
}

static uint32_t open_font(xc *c, const char *name, int *ok) {
  uint32_t f = xc_id(c);
  rq_begin(c, 45, 0);
  rq32(c, f);
  rq16(c, (uint32_t)strlen(name));
  rq16(c, 0);
  rqbytes(c, name, strlen(name));
  uint16_t s = rq_send(c);
  xc_sync(c);
  xerr e;
  *ok = !xc_take_error(c, s, &e);
  if (!*ok && e.code != 15)
    printf("FAIL open %s: error %d\n", name, e.code), nfail++;
  return f;
}

static int query(xc *c, uint32_t f, finfo *q) {
  memset(q, 0, sizeof *q);
  unsigned char *r = xc_reply(c, xc_simple(c, 47, f));
  if (!r)
    return 0;
  q->lo = rdci(c, r + 8);
  q->hi = rdci(c, r + 24);
  q->minc = x16(c, r + 40);
  q->maxc = x16(c, r + 42);
  q->defc = x16(c, r + 44);
  q->nprops = x16(c, r + 46);
  q->row1 = r[49];
  q->row2 = r[50];
  q->all = r[51];
  q->asc = s16(c, r + 52);
  q->desc = s16(c, r + 54);
  q->nchars = (int)x32(c, r + 56);
  q->props = malloc((size_t)q->nprops * 8 + 8);
  for (int i = 0; i < 2 * q->nprops; i++)
    q->props[i] = x32(c, r + 60 + 4 * i);
  q->c = malloc((size_t)q->nchars * sizeof(ci) + 1);
  for (int i = 0; i < q->nchars; i++)
    q->c[i] = rdci(c, r + 60 + 8 * q->nprops + 12 * (size_t)i);
  free(r);
  return 1;
}
static void drop(finfo *q) {
  free(q->props);
  free(q->c);
}
static const ci *info(const finfo *q, int code) {
  static const ci none;
  int row = code >> 8, col = code & 255;
  if (row < q->row1 || row > q->row2 || col < q->minc || col > q->maxc)
    return &none;
  return &q->c[(row - q->row1) * (q->maxc - q->minc + 1) + col - q->minc];
}

enum { W = 400, H = 80, X0 = 60, Y0 = 50 };
static uint32_t pm, gc;

static void clear(xc *c) {
  rq_begin(c, 56, 0);
  rq32(c, gc);
  rq32(c, 0x4 | 0x8);
  rq32(c, 0);
  rq32(c, 0x0000ff);
  rq_send(c);
  rq_begin(c, 70, 0);
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, 0);
  rq16(c, 0);
  rq16(c, W);
  rq16(c, H);
  rq_send(c);
  rq_begin(c, 56, 0);
  rq32(c, gc);
  rq32(c, 0x4);
  rq32(c, 0xffffff);
  rq_send(c);
}
static void set_font(xc *c, uint32_t f) {
  rq_begin(c, 56, 0);
  rq32(c, gc);
  rq32(c, 0x4000);
  rq32(c, f);
  rq_send(c);
}
static void image_text(xc *c, int x, int y, const char *s, int n) {
  rq_begin(c, 76, (uint8_t)n);
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rqbytes(c, s, (size_t)n);
  rq_send(c);
}
/* the box of pixels of a colour; 0 if there are none */
static int box(xc *c, uint32_t color, int b[4]) {
  uint32_t *px = xc_get_image(c, pm, 0, 0, W, H, NULL);
  b[0] = W;
  b[1] = H;
  b[2] = b[3] = -1;
  for (int y = 0; px && y < H; y++)
    for (int x = 0; x < W; x++)
      if (px[y * W + x] == color) {
        b[0] = x < b[0] ? x : b[0];
        b[1] = y < b[1] ? y : b[1];
        b[2] = x > b[2] ? x : b[2];
        b[3] = y > b[3] ? y : b[3];
      }
  free(px);
  return b[2] >= 0;
}

/* a font's description against its own drawing */
static void check_font(xc *c, const char *name) {
  int ok;
  uint32_t f = open_font(c, name, &ok);
  char nm[160];
  snprintf(nm, sizeof nm, "font %s", name);
  CHECK(nm, ok, "cannot be opened");
  if (!ok)
    return;
  finfo q;
  if (!query(c, f, &q)) {
    CHECK(nm, 0, "no QueryFont reply");
    return;
  }
  set_font(c, f);
  int bad = 0;
  static const char probe[] = "AgjWi_|~\351@";
  for (int i = 0; probe[i]; i++) {
    const ci *k = info(&q, (unsigned char)probe[i]);
    clear(c);
    image_text(c, X0, Y0, probe + i, 1);
    int b[4];
    int any = box(c, 0xffffff, b);
    if (any != (k->rsb > k->lsb && k->asc + k->desc > 0) ||
        (any && (b[0] != X0 + k->lsb || b[2] + 1 != X0 + k->rsb || b[1] != Y0 - k->asc || b[3] + 1 != Y0 + k->desc))) {
      printf("  %s '%c': told %d..%d %d/%d, drawn %d..%d %d..%d\n", name, probe[i], k->lsb, k->rsb, k->asc, k->desc,
             b[0] - X0, b[2] + 1 - X0, b[1] - Y0, b[3] + 1 - Y0);
      bad++;
    }
  }
  CHECK(nm, !bad, "%d characters are not drawn as described", bad);
  /* a string: extents, and the ImageText background box */
  static const char str[] = "Hamburgefonstiv 0123, (Q)";
  int n = (int)strlen(str), sum = 0, l = 1 << 20, rr = -(1 << 20), asc = -999, desc = -999;
  for (int i = 0; i < n; i++) {
    const ci *k = info(&q, str[i]);
    l = sum + k->lsb < l ? sum + k->lsb : l;
    rr = sum + k->rsb > rr ? sum + k->rsb : rr;
    asc = k->asc > asc ? k->asc : asc;
    desc = k->desc > desc ? k->desc : desc;
    sum += k->w;
  }
  rq_begin(c, 48, (uint8_t)(n & 1));
  rq32(c, f);
  for (int i = 0; i < n; i++) {
    rq8(c, 0);
    rq8(c, (unsigned char)str[i]);
  }
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK(nm, r && s16(c, r + 8) == q.asc && s16(c, r + 10) == q.desc && s16(c, r + 12) == asc && s16(c, r + 14) == desc &&
                (int)x32(c, r + 16) == sum && (int)x32(c, r + 20) == l && (int)x32(c, r + 24) == rr,
        "QueryTextExtents differs from the characters (width %d, sum %d)", r ? (int)x32(c, r + 16) : -1, sum);
  free(r);
  if (sum < W - X0) {
    clear(c);
    image_text(c, X0, Y0, str, n);
    int b[4];
    box(c, 0xffffff, b);
    CHECK(nm, b[0] == X0 + l && b[2] + 1 == X0 + rr && b[1] == Y0 - asc && b[3] + 1 == Y0 + desc,
          "string ink %d..%d, extents %d..%d", b[0] - X0, b[2] + 1 - X0, l, rr);
    /* the background: the glyphs' ink may cover its edges, so blank the ink */
    rq_begin(c, 56, 0);
    rq32(c, gc);
    rq32(c, 0x4);
    rq32(c, 0xff);
    rq_send(c);
    image_text(c, X0, Y0, str, n);
    box(c, 0xff, b);
    int il = l < 0 ? l : 0, ir = rr > sum ? rr : sum, ia = asc > q.asc ? asc : q.asc, id = desc > q.desc ? desc : q.desc;
    CHECK(nm, b[0] == X0 + il && b[2] + 1 == X0 + ir && b[1] == Y0 - ia && b[3] + 1 == Y0 + id,
          "background box %d..%d %d..%d", b[0] - X0, b[2] + 1 - X0, b[1] - Y0, b[3] + 1 - Y0);
  }
  /* bounds hold for every existing character */
  int out = 0;
  for (int i = 0; i < q.nchars; i++) {
    const ci *k = &q.c[i];
    if (!k->w && !k->lsb && !k->rsb && !k->asc && !k->desc)
      continue;
    out += k->w < q.lo.w || k->w > q.hi.w || k->lsb < q.lo.lsb || k->rsb > q.hi.rsb || k->asc > q.hi.asc || k->desc > q.hi.desc;
  }
  CHECK(nm, !out, "%d characters outside the bounds", out);
  drop(&q);
  xc_simple(c, 46, f);
}

static void check_cell(xc *c, const char *name, int w, int asc, int desc) {
  int ok;
  uint32_t f = open_font(c, name, &ok);
  finfo q;
  if (!ok || !query(c, f, &q)) {
    CHECK(name, 0, "cannot be opened");
    return;
  }
  CHECK(name, q.lo.w == w && q.hi.w == w && q.asc == asc && q.desc == desc, "cell %d..%d, %d/%d", q.lo.w, q.hi.w, q.asc,
        q.desc);
  CHECK(name, q.lo.lsb >= 0 && q.hi.rsb <= w && q.hi.asc <= asc && q.hi.desc <= desc, "ink leaves the cell");
  drop(&q);
  xc_simple(c, 46, f);
}

static int list(xc *c, const char *pat, int max, char *first, size_t cap) {
  rq_begin(c, 49, 0);
  rq16(c, (uint32_t)max);
  rq16(c, (uint32_t)strlen(pat));
  rqbytes(c, pat, strlen(pat));
  unsigned char *r = xc_reply(c, rq_send(c));
  if (!r)
    return -1;
  int n = x16(c, r + 8);
  size_t total = (size_t)x32(c, r + 4) * 4, o = 0;
  for (int i = 0; i < n; i++) {
    if (o >= total)
      return -2;
    if (i == 0 && first)
      snprintf(first, cap, "%.*s", r[32 + o], (char *)r + 33 + o);
    o += 1u + r[32 + o];
  }
  free(r);
  return n;
}

static void t_names(xc *c) {
  int ok;
  open_font(c, "no-such-font", &ok);
  CHECK("badname", !ok, "opened");
  open_font(c, "-*-nosuchfamily-medium-r-normal--12-120-75-75-p-0-iso8859-1", &ok);
  CHECK("badname.xlfd", !ok, "opened");
  CHECK("list.fixed", list(c, "fixed", 10, NULL, 0) >= 1, "fixed not listed");
  CHECK("list.none", list(c, "no-such-font", 10, NULL, 0) == 0, "listed");
  CHECK("list.max", list(c, "*", 3, NULL, 0) == 3, "maximum ignored");
  if (!is_bx)
    return;
  char nm[256] = "";
  CHECK("list.wild", list(c, "-*-helvetica-bold-r-*-*-14-*-*-*-*-*-iso8859-1", 10, nm, sizeof nm) == 1 &&
                         !strcmp(nm, "-adobe-helvetica-bold-r-normal--14-140-75-75-p-82-iso8859-1"),
        "got %s", nm);
  CHECK("list.scaled", list(c, "-adobe-times-medium-r-normal--31-*-75-75-p-*-iso8859-1", 10, nm, sizeof nm) == 1 &&
                           strstr(nm, "--31-") != NULL && strstr(nm, "-75-75-p-") != NULL, "got %s", nm);
  uint32_t f = open_font(c, nm, &ok);
  CHECK("open.scaled", ok, "the listed name cannot be opened");
  finfo q;
  if (ok && query(c, f, &q)) {
    uint32_t a_font = xc_intern(c, "FONT", 1), a_px = xc_intern(c, "PIXEL_SIZE", 1), full = xc_intern(c, nm, 1);
    int got = 0;
    for (int i = 0; i < q.nprops; i++)
      got |= (q.props[2 * i] == a_font && q.props[2 * i + 1] == full) | (q.props[2 * i] == a_px && q.props[2 * i + 1] == 31) << 1;
    CHECK("props", got == 3, "FONT/PIXEL_SIZE wrong (%d)", got);
    CHECK("scaled.size", q.asc + q.desc >= 28 && q.asc + q.desc <= 48, "%d/%d for 31 pixels", q.asc, q.desc);
    drop(&q);
  }
  int n = list(c, "-*", 5000, NULL, 0);
  CHECK("list.all", n > 100, "%d names", n);
  static const char *const open_these[] = {
      "variable", "-*-*-medium-r-normal-*-14-*-*-*-*-*-iso8859-1", "-*-fixed-medium-r-*-*-20-*-*-*-*-*-*-*",
      "*helvetica*bold*18*", "-*-lucidatypewriter-medium-*-*-*-12-*-*-*-*-*-*-*", "-adobe-helvetica-medium-r-*-*-*-120-100-100-*-*-*-*",
      "-ADOBE-Courier-Bold-O-Normal--12-120-75-75-M-70-ISO8859-1", "-*-times-medium-r-normal--16-*-*-*-*-*-koi8-r",
      "-*-helvetica-medium-r-normal--16-*-*-*-*-*-iso8859-15"};
  for (size_t i = 0; i < sizeof open_these / sizeof *open_these; i++) {
    f = open_font(c, open_these[i], &ok);
    CHECK("open.patterns", ok, "%s", open_these[i]);
  }
  /* ListFontsWithInfo: one reply per name, then the empty one */
  rq_begin(c, 50, 0);
  rq16(c, 5);
  static const char pat[] = "-misc-fixed-medium-r-normal--1*-iso8859-1";
  rq16(c, sizeof pat - 1);
  rqbytes(c, pat, sizeof pat - 1);
  uint16_t s = rq_send(c);
  int names = 0, good = 1;
  for (;;) {
    unsigned char *r = xc_reply(c, s);
    if (!r) {
      good = 0;
      break;
    }
    int k = r[1];
    if (k) {
      names++;
      int np = x16(c, r + 46);
      good &= k > 30 && !memcmp(r + 60 + 8 * np, "-misc-fixed", 11) && s16(c, r + 52) > 0 && x32(c, r + 56) == (uint32_t)(5 - names);
    } else {
      good &= x32(c, r + 4) == 7;
    }
    free(r);
    if (!k)
      break;
  }
  CHECK("listwithinfo", good && names == 5, "%d names, good %d", names, good);
}

static void poly8(xc *c, int x, int y, const unsigned char *items, size_t n, int op) {
  rq_begin(c, (uint8_t)op, 0);
  rq32(c, pm);
  rq32(c, gc);
  rq16(c, (uint32_t)x);
  rq16(c, (uint32_t)y);
  rqbytes(c, items, n);
  rq_send(c);
}

static void t_items(xc *c, const char *f1name, const char *f2name) {
  int ok1, ok2;
  uint32_t f1 = open_font(c, f1name, &ok1), f2 = open_font(c, f2name, &ok2);
  finfo q1, q2;
  if (!ok1 || !ok2 || !query(c, f1, &q1) || !query(c, f2, &q2)) {
    CHECK("items", 0, "fonts missing");
    return;
  }
  /* "ab", then 5 pixels further "c", then "d" in the other font: the same
   * pixels as four separate ImageTexts at the computed places */
  set_font(c, f1);
  clear(c);
  unsigned char it[] = {2, 0, 'a', 'b', 1, 5, 'c', 255, (unsigned char)(f2 >> 24), (unsigned char)(f2 >> 16),
                        (unsigned char)(f2 >> 8), (unsigned char)f2, 1, 0xfe, 'd'};
  poly8(c, X0, Y0, it, sizeof it, 74);
  uint32_t *a = xc_get_image(c, pm, 0, 0, W, H, NULL);
  /* the GC has the second font now */
  finfo qg;
  CHECK("items.gcfont", query(c, gc, &qg) && qg.asc == q2.asc && qg.hi.w == q2.hi.w, "the GC kept its font");
  drop(&qg);
  clear(c);
  set_font(c, f1);
  int x = X0;
  rq_begin(c, 56, 0);
  rq32(c, gc);
  rq32(c, 0x8);
  rq32(c, 0);   /* background as cleared */
  rq_send(c);
  image_text(c, x, Y0, "ab", 2);
  x += info(&q1, 'a')->w + info(&q1, 'b')->w + 5;
  image_text(c, x, Y0, "c", 1);
  x += info(&q1, 'c')->w - 2;
  set_font(c, f2);
  poly8(c, x, Y0, (const unsigned char *)"\001\000d", 3, 74);
  uint32_t *b = xc_get_image(c, pm, 0, 0, W, H, NULL);
  int diff = 0;
  for (int i = 0; a && b && i < W * H; i++)
    diff += a[i] != b[i];
  CHECK("items.pixels", a && b && !diff, "%d pixels differ", diff);
  free(b);
  /* the 16-bit form of the same items */
  set_font(c, f1);
  clear(c);
  unsigned char it2[] = {2, 0, 0, 'a', 0, 'b', 1, 5, 0, 'c', 255, (unsigned char)(f2 >> 24), (unsigned char)(f2 >> 16),
                         (unsigned char)(f2 >> 8), (unsigned char)f2, 1, 0xfe, 0, 'd'};
  poly8(c, X0, Y0, it2, sizeof it2, 75);
  b = xc_get_image(c, pm, 0, 0, W, H, NULL);
  diff = 0;
  for (int i = 0; a && b && i < W * H; i++)
    diff += a[i] != b[i];
  CHECK("items.poly16", a && b && !diff, "%d pixels differ", diff);
  free(a);
  free(b);
  /* a font that does not exist: BadFont */
  unsigned char badf[] = {255, 0, 0, 0x7f, 1, 1, 0, 'x'};
  poly8(c, X0, Y0, badf, sizeof badf, 74);
  uint16_t s = c->seq;
  xc_sync(c);
  xerr e;
  CHECK("items.badfont", xc_take_error(c, s, &e) && e.code == 7, "no BadFont");
  /* the GC keeps a closed font */
  set_font(c, f1);
  xc_simple(c, 46, f1);
  xc_simple(c, 46, f2);
  clear(c);
  image_text(c, X0, Y0, "A", 1);
  int bb[4];
  CHECK("closed.font", box(c, 0xffffff, bb) && query(c, gc, &qg) && qg.asc == q1.asc, "unusable after CloseFont");
  drop(&qg);
  s = xc_simple(c, 47, f1);
  xc_sync(c);
  CHECK("closed.id", xc_take_error(c, s, &e) && e.code == 7, "still queryable");
  drop(&q1);
  drop(&q2);
}

static void t_unicode(xc *c) {
  int ok;
  uint32_t f = open_font(c, "-misc-fixed-medium-r-normal--18-120-100-100-c-90-iso10646-1", &ok);
  finfo q;
  CHECK("unicode.open", ok && query(c, f, &q), "missing");
  if (!ok)
    return;
  CHECK("unicode.rows", q.row1 == 0 && q.row2 >= 0x25 && q.minc == 0 && q.maxc == 255 && q.nchars == 256 * (q.row2 + 1),
        "rows %d..%d chars %d", q.row1, q.row2, q.nchars);
  set_font(c, f);
  clear(c);
  /* a horizontal and a vertical line: they reach the cell's edges */
  unsigned char t[] = {2, 0, 0x25, 0x00, 0x25, 0x3c};
  poly8(c, X0, Y0, t, sizeof t, 75);
  int b[4];
  box(c, 0xffffff, b);
  CHECK("unicode.boxdrawing", b[0] == X0 && b[2] == X0 + 17 && b[1] == Y0 - q.asc && b[3] == Y0 + q.desc - 1,
        "%d..%d %d..%d", b[0] - X0, b[2] - X0, b[1] - Y0, b[3] - Y0);
  drop(&q);
  /* text widths of a proportional Unicode font come from its rows */
  f = open_font(c, "-adobe-times-medium-r-normal--18-*-*-*-*-*-iso10646-1", &ok);
  if (ok && query(c, f, &q)) {
    const ci *k = info(&q, 0x3a9);   /* Omega */
    const ci *m = info(&q, 0x416);
    CHECK("unicode.greek", k->w > 5 && m->w > 5 && k->rsb > k->lsb, "no Greek or Cyrillic");
    drop(&q);
  } else {
    CHECK("unicode.times", 0, "missing");
  }
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  xc *c = calloc(1, sizeof *c);
  if (!c || xc_open(c, argc > 1 && argv[1][0] == 'B') != 0) {
    printf("FAIL connect\n");
    return 1;
  }
  is_bx = strncmp(c->vendor, "BX", 2) == 0;
  pm = xc_id(c);
  gc = xc_id(c);
  rq_begin(c, 53, 24);
  rq32(c, pm);
  rq32(c, c->root);
  rq16(c, W);
  rq16(c, H);
  rq_send(c);
  xc_create_gc(c, gc, pm, 0, NULL);
  int ok;
  finfo q;
  uint32_t f = open_font(c, "fixed", &ok);
  if (ok && query(c, f, &q)) {
    printf("REF font.fixed w%d..%d %d/%d chars %d..%d rows %d..%d n%d default %d\n", q.lo.w, q.hi.w, q.asc, q.desc, q.minc,
           q.maxc, q.row1, q.row2, q.nchars, q.defc);
    drop(&q);
  }
  /* a GC without a font has the default font */
  CHECK("gc.default", query(c, gc, &q) && q.hi.w == 6 && q.asc == 11, "not fixed");
  drop(&q);
  t_names(c);
  check_font(c, "fixed");
  check_cell(c, "fixed", 6, 11, 2);
  t_items(c, "fixed", is_bx ? "10x20" : "fixed");
  if (is_bx) {
    static const struct { const char *n; int w, a, d; } cell[] = {
        {"6x13", 6, 11, 2}, {"7x13", 7, 11, 2}, {"8x13", 8, 11, 2}, {"9x15", 9, 12, 3}, {"10x20", 10, 16, 4},
        {"5x7", 5, 6, 1}, {"6x13bold", 6, 11, 2}, {"9x15bold", 9, 12, 3}, {"12x24", 12, 22, 2},
        {"-misc-fixed-medium-r-normal--15-140-75-75-c-90-iso10646-1", 9, 12, 3}};
    for (size_t i = 0; i < sizeof cell / sizeof *cell; i++)
      check_cell(c, cell[i].n, cell[i].w, cell[i].a, cell[i].d);
    static const char *const fonts[] = {
        "9x15", "7x13bold", "variable", "-adobe-helvetica-medium-r-normal--12-120-75-75-p-67-iso8859-1",
        "-adobe-helvetica-bold-o-normal--24-240-75-75-p-138-iso8859-1", "-adobe-times-medium-i-normal--18-180-75-75-p-94-iso8859-1",
        "-adobe-courier-medium-r-normal--14-140-75-75-m-90-iso8859-1"};
    for (size_t i = 0; i < sizeof fonts / sizeof *fonts; i++)
      check_font(c, fonts[i]);
    t_items(c, "-adobe-helvetica-medium-r-normal--18-*-*-*-*-*-iso8859-1", "9x15");
    t_unicode(c);
    /* the time to describe a big Unicode font */
    double t0 = xc_now();
    f = open_font(c, "-adobe-helvetica-medium-r-normal--14-*-*-*-*-*-iso10646-1", &ok);
    if (ok && query(c, f, &q)) {
      printf("font.unicode: %d entries described in %.0f ms\n", q.nchars, (xc_now() - t0) * 1e3);
      drop(&q);
    }
    set_font(c, f);
    static const char line[] = "The quick brown fox jumps over the lazy dog. 0123456789 The quick brown fox";
    t0 = xc_now();
    for (int i = 0; i < 2000; i++)
      image_text(c, 0, 20 + i % 40, line, (int)sizeof line - 1);
    xc_sync(c);
    printf("font.speed: %.2f million characters/s (ImageText8)\n", 2000.0 * (sizeof line - 1) / (xc_now() - t0) / 1e6);
  }
  const char *dump = getenv("BX_DUMP");   /* BX_DUMP=dir: a sample page */
  if (dump) {
    static const char *const sample[] = {"fixed", "9x15bold", "-*-helvetica-medium-r-*-*-14-*-*-*-*-*-iso8859-1",
                                         "-*-times-medium-i-*-*-18-*-*-*-*-*-iso8859-1"};
    clear(c);
    for (int i = 0; i < 4; i++) {
      int o;
      set_font(c, open_font(c, sample[i], &o));
      if (o)
        image_text(c, 5, 15 + 19 * i, "Hamburgefonstiv 0123 \016\022\022\013 The quick brown fox", 46);
    }
    uint32_t *px = xc_get_image(c, pm, 0, 0, W, H, NULL);
    char path[512];
    snprintf(path, sizeof path, "%s/font.ppm", dump);
    FILE *fp = fopen(path, "wb");
    if (fp && px) {
      fprintf(fp, "P6\n%d %d\n255\n", W, H);
      for (int i = 0; i < W * H; i++)
        fprintf(fp, "%c%c%c", (int)(px[i] >> 16 & 255), (int)(px[i] >> 8 & 255), (int)(px[i] & 255));
    }
    if (fp)
      fclose(fp);
    free(px);
  }
  xerr e;
  CHECK("no.errors", !xc_take_error(c, 0, &e), "error %d (request %d) left", e.code, e.major);
  printf("font: %d passed, %d failed\n", npass, nfail);
  return nfail ? 1 : 0;
}
