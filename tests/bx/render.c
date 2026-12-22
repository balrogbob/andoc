/* render.c - the RENDER extension of BX: render.exe l|B [IMAGES]
 *
 * Checks replies and errors, and draws scenes covering the operators,
 * repeats, transforms, filters, gradients, trapezoids, triangles, glyphs and
 * clipping. Every scene's pixels are appended to the file IMAGES.
 *
 *   render cmp REF.img BX.img TOLERANCE
 *
 * compares two such files, one from the reference server: no channel of any
 * pixel may differ by more than TOLERANCE (run.sh uses 1: the protocol does
 * not define rounding), except in the scenes listed in known[] below. */
#include "xtest.h"

static xext R;
static FILE *img;
static uint32_t f_argb, f_rgb, f_a8, f_a4, f_a1, f_visual;

/* ---- comparison ---- */

/* scenes with a larger allowance: {name prefix, tolerance, pixels that may exceed it} */
static const struct {
  const char *name;
  int tol, npix;
} known[] = {
  {"", 0, 0},
  /* the reference computes some blend modes from operands already rounded
   * to 8 bits, BX in floating point */
  {"op.blend.", 2, 0},
  /* pixels exactly on a hard edge between two stops */
  {"grad.", 1, 4},
};

typedef struct image {
  char name[48];
  int32_t w, h;
  uint32_t *px;
} image;

static int img_read(FILE *f, image *m) {
  if (fread(m->name, 1, 48, f) != 48 || fread(&m->w, 4, 1, f) != 1 || fread(&m->h, 4, 1, f) != 1)
    return 0;
  size_t n = (size_t)m->w * m->h;
  m->px = malloc(n * 4 + 1);
  return fread(m->px, 4, n, f) == n;
}

static int compare(const char *a, const char *b, int tol) {
  FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
  if (!fa || !fb) {
    printf("FAIL cannot open %s or %s\n", a, b);
    return 1;
  }
  image x, y;
  int scenes = 0, exact = 0, bad = 0, worst = 0;
  while (img_read(fa, &x)) {
    if (!img_read(fb, &y) || strcmp(x.name, y.name) || x.w != y.w || x.h != y.h) {
      printf("FAIL scene %s is missing\n", x.name);
      return 1;
    }
    int t = tol, allow = 0, max = 0, n = 0, over = 0, at = -1;
    for (size_t i = 1; i < sizeof known / sizeof known[0]; i++)
      if (!strncmp(x.name, known[i].name, strlen(known[i].name))) {
        t = known[i].tol;
        allow = known[i].npix;
      }
    for (int i = 0; i < x.w * x.h; i++) {
      int d = 0;
      for (int k = 0; k < 32; k += 8) {
        int e = abs((int)(x.px[i] >> k & 255) - (int)(y.px[i] >> k & 255));
        if (e > d)
          d = e;
      }
      n += d != 0;
      if (d > t) {
        over++;
        if (at < 0)
          at = i;
      }
      if (d > max)
        max = d;
    }
    scenes++;
    exact += n == 0;
    if (max > worst)
      worst = max;
    if (over > allow) {
      bad++;
      printf("FAIL %s: %d pixels differ, %d by more than %d (max %d; at %d,%d: %08x, not %08x)\n", x.name, n, over, t, max,
             at % x.w, at / x.w, y.px[at], x.px[at]);
    } else if (getenv("BX_VERBOSE") && n) {
      printf("%s: %d pixels differ by at most %d\n", x.name, n, max);
    }
    free(x.px);
    free(y.px);
  }
  printf("render images: %d of %d scenes identical, largest difference %d/255, %d bad\n", exact, scenes, worst, bad);
  return bad || !scenes;
}

/* ---- requests ---- */

static void shot(xc *c, const char *name, uint32_t d, int w, int h) {
  uint32_t *px = xt_get(c, d, 0, 0, w, h);
  if (!px) {
    CHECK(name, 0, "GetImage failed");
    return;
  }
  char nm[48];
  memset(nm, 0, sizeof nm);
  snprintf(nm, sizeof nm, "%s", name);
  int32_t s[2] = {w, h};
  if (img) {
    fwrite(nm, 1, 48, img);
    fwrite(s, 4, 2, img);
    fwrite(px, 4, (size_t)w * h, img);
  }
  free(px);
}

static uint32_t picture(xc *c, uint32_t d, uint32_t fmt, uint32_t mask, const uint32_t *v) {
  uint32_t p = xc_id(c);
  rq_begin(c, R.op, 4);
  rq32(c, p);
  rq32(c, d);
  rq32(c, fmt);
  rq32(c, mask);
  for (; mask; mask &= mask - 1)
    rq32(c, *v++);
  rq_send(c);
  return p;
}

static void change(xc *c, uint32_t p, int bit, uint32_t v) {
  rq_begin(c, R.op, 5);
  rq32(c, p);
  rq32(c, 1u << bit);
  rq32(c, v);
  rq_send(c);
}

static void free_pic(xc *c, uint32_t p) {
  rq_begin(c, R.op, 7);
  rq32(c, p);
  rq_send(c);
}

static uint16_t composite(xc *c, int op, uint32_t s, uint32_t m, uint32_t d, int sx, int sy, int mx, int my, int dx,
                          int dy, int w, int h) {
  rq_begin(c, R.op, 8);
  rq32(c, (uint32_t)op);   /* the pad bytes do not matter */
  if (c->msb) {
    c->rq[c->rqlen - 4] = (unsigned char)op;
  }
  rq32(c, s);
  rq32(c, m);
  rq32(c, d);
  rq16(c, (uint32_t)sx);
  rq16(c, (uint32_t)sy);
  rq16(c, (uint32_t)mx);
  rq16(c, (uint32_t)my);
  rq16(c, (uint32_t)dx);
  rq16(c, (uint32_t)dy);
  rq16(c, (uint32_t)w);
  rq16(c, (uint32_t)h);
  return rq_send(c);
}

static uint32_t solid(xc *c, uint32_t argb) {
  uint32_t p = xc_id(c);
  rq_begin(c, R.op, 33);
  rq32(c, p);
  rq16(c, (argb >> 16 & 255) * 257);
  rq16(c, (argb >> 8 & 255) * 257);
  rq16(c, (argb & 255) * 257);
  rq16(c, (argb >> 24) * 257);
  rq_send(c);
  return p;
}

static void transform(xc *c, uint32_t p, const double *m) {
  rq_begin(c, R.op, 28);
  rq32(c, p);
  for (int i = 0; i < 9; i++)
    rq32(c, (uint32_t)(int32_t)(m[i] * 65536));
  rq_send(c);
}

static void filter(xc *c, uint32_t p, const char *name, int n, const double *v) {
  rq_begin(c, R.op, 30);
  rq32(c, p);
  rq16(c, (uint32_t)strlen(name));
  rq16(c, 0);
  rqbytes(c, name, strlen(name));
  rqpad(c);
  for (int i = 0; i < n; i++)
    rq32(c, (uint32_t)(int32_t)(v[i] * 65536));
  rq_send(c);
}

static uint32_t rnd = 1;
static uint32_t rand32(void) {
  rnd ^= rnd << 13;
  rnd ^= rnd >> 17;
  rnd ^= rnd << 5;
  return rnd;
}

/* premultiplied noise with plenty of fully transparent and opaque pixels */
static void noise(uint32_t *px, int n, uint32_t seed) {
  rnd = seed;
  for (int i = 0; i < n; i++) {
    uint32_t r = rand32(), a = r & 7 ? r >> 24 : r & 8 ? 255 : 0, v = a << 24;
    for (int k = 0; k < 24; k += 8)
      v |= (rand32() >> 8) % (a + 1) << k;
    px[i] = v;
  }
}

enum { W = 64, H = 32 };

static uint32_t noise_pixmap(xc *c, int depth, uint32_t seed) {
  static uint32_t px[W * H];
  noise(px, W * H, seed);
  uint32_t p = xt_pixmap(c, depth, W, H);
  xt_put(c, p, depth, px, W, H);
  return p;
}

/* ---- scenes ---- */

static void t_queries(xc *c) {
  rq_begin(c, R.op, 0);
  rq32(c, 0);
  rq32(c, 11);
  unsigned char *r = xc_reply(c, rq_send(c));
  CHECK("render.version", r && x32(c, r + 8) == 0 && x32(c, r + 12) == 11, "not 0.11");
  free(r);
  rq_begin(c, R.op, 1);
  r = xc_reply(c, rq_send(c));
  CHECK("render.formats", r != NULL, "no reply");
  if (!r)
    return;
  uint32_t nf = x32(c, r + 8), ns = x32(c, r + 12), nd = x32(c, r + 16), nv = x32(c, r + 20);
  unsigned char *p = r + 32;
  for (uint32_t i = 0; i < nf; i++, p += 28) {
    uint32_t id = x32(c, p);
    int d = p[5], rs = x16(c, p + 8), rm = x16(c, p + 10), as = x16(c, p + 20), am = x16(c, p + 22);
    if (p[4] != 1)
      continue;
    if (d == 32 && rs == 16 && rm == 255 && as == 24 && am == 255)
      f_argb = id;
    if (d == 24 && rs == 16 && rm == 255 && am == 0)
      f_rgb = id;
    if (d == 8 && rm == 0 && am == 255)
      f_a8 = id;
    if (d == 4 && rm == 0 && am == 15)
      f_a4 = id;
    if (d == 1 && rm == 0 && am == 1)
      f_a1 = id;
  }
  CHECK("render.formats.standard", f_argb && f_rgb && f_a8 && f_a1 && (f_a4 || !is_bx), "a standard format is missing");
  CHECK("render.formats.length", x32(c, r + 4) * 4 == nf * 28 + ns * 8 + nd * 8 + nv * 8 + x32(c, r + 24) * 4, "bad length");
  for (uint32_t s = 0; s < ns; s++) {
    uint32_t depths = x32(c, p);
    p += 8;
    for (uint32_t i = 0; i < depths; i++) {
      int n = x16(c, p + 2);
      p += 8;
      for (int k = 0; k < n; k++, p += 8)
        if (x32(c, p) == c->root_visual)
          f_visual = x32(c, p + 4);
    }
  }
  CHECK("render.formats.visual", f_visual == f_rgb, "the root visual has format %x", f_visual);
  free(r);
  rq_begin(c, R.op, 29);
  rq32(c, c->root);
  r = xc_reply(c, rq_send(c));
  int found = 0;
  if (r) {
    uint32_t na = x32(c, r + 8), n = x32(c, r + 12);
    p = r + 32 + ((na * 2 + 3) & ~3u);
    for (uint32_t i = 0; i < n; i++) {
      found |= p[0] == 7 && !memcmp(p + 1, "nearest", 7) ? 1 : p[0] == 8 && !memcmp(p + 1, "bilinear", 8) ? 2 :
               p[0] == 4 && !memcmp(p + 1, "good", 4) ? 4 : p[0] == 4 && !memcmp(p + 1, "best", 4) ? 8 : 0;
      p += 1 + p[0];
    }
  }
  CHECK("render.filters", found == 15, "found %d", found);
  free(r);
}

static void t_errors(xc *c) {
  uint32_t pm = xt_pixmap(c, 32, 8, 8), v[1] = {9};
  uint32_t p = picture(c, pm, f_argb, 0, NULL), s = solid(c, 0xff00ff00);
  int e;
  uint16_t q = composite(c, 99, s, 0, p, 0, 0, 0, 0, 0, 0, 8, 8);
  CHECK("render.err.op", (e = xt_err(c, q)) == R.error + 2 || (!is_bx && e == 2), "error %d, not BadPictOp", e);
  q = composite(c, 3, 0x1fffff0, 0, p, 0, 0, 0, 0, 0, 0, 8, 8);
  CHECK("render.err.picture", xt_err(c, q) == R.error + 1, "no BadPicture");
  q = composite(c, 3, p, 0, s, 0, 0, 0, 0, 0, 0, 8, 8);
  CHECK("render.err.dst", xt_err(c, q) == 9, "no BadDrawable for a source-only destination");
  picture(c, pm, f_rgb, 0, NULL);
  CHECK("render.err.match", xt_err(c, c->seq) == 8, "no BadMatch");
  picture(c, pm, 0x7777777, 0, NULL);
  CHECK("render.err.format", xt_err(c, c->seq) == R.error, "no BadPictFormat");
  picture(c, pm, f_argb, 1, v);
  CHECK("render.err.repeat", xt_err(c, c->seq) == 2, "no BadValue");
  free_pic(c, p);
  q = composite(c, 3, s, 0, p, 0, 0, 0, 0, 0, 0, 8, 8);
  CHECK("render.err.freed", xt_err(c, q) == R.error + 1, "no BadPicture after FreePicture");
  filter(c, s, "sharpest", 0, NULL);
  CHECK("render.err.filter", xt_err(c, c->seq) == 15, "no BadName");
  free_pic(c, s);
  xc_simple(c, 54, pm);
}

static void t_ops(xc *c) {
  static const struct {
    const char *name;
    int lo, hi;
  } fam[] = {{"pd", 0, 13}, {"disjoint", 0x10, 0x1b}, {"conjoint", 0x20, 0x2b}, {"blend", 0x30, 0x3e}};
  uint32_t sp = noise_pixmap(c, 32, 11), mp = noise_pixmap(c, 32, 22), m8 = xt_pixmap(c, 8, W, H);
  uint32_t s = picture(c, sp, f_argb, 0, NULL), m = picture(c, mp, f_argb, 0, NULL), mm = picture(c, m8, f_a8, 0, NULL);
  uint32_t one = 1, mca = picture(c, mp, f_argb, 1u << 12, &one);
  composite(c, 1, m, 0, mm, 0, 0, 0, 0, 0, 0, W, H);
  shot(c, "store.a8", m8, W, H);
  for (size_t f = 0; f < 4; f++)
    for (int op = fam[f].lo; op <= fam[f].hi; op++)
      for (int k = 0; k < 5; k++) {
        static const char *kind[] = {"plain", "mask", "ca", "rgb", "a8"};
        /* the reference does not apply masks to the blue channel in the hue,
         * saturation, colour and luminosity modes: compare them without */
        int hsl = op >= 0x3b;
        if (hsl && k == 1)
          continue;
        int depth = k == 3 ? 24 : k == 4 ? 8 : 32;
        uint32_t dp = noise_pixmap(c, depth == 8 ? 32 : depth, 33), t = 0;
        if (depth == 8) {
          uint32_t p = picture(c, dp, f_argb, 0, NULL);
          t = xt_pixmap(c, 8, W, H);
          uint32_t q = picture(c, t, f_a8, 0, NULL);
          composite(c, 1, p, 0, q, 0, 0, 0, 0, 0, 0, W, H);
          free_pic(c, p);
          free_pic(c, q);
          xc_simple(c, 54, dp);
          dp = t;
        }
        uint32_t d = picture(c, dp, depth == 32 ? f_argb : depth == 24 ? f_rgb : f_a8, 0, NULL);
        composite(c, op, s, k == 1 || (k == 3 && !hsl) ? mm : k == 2 ? mca : 0, d, 0, 0, 0, 0, 0, 0, W, H);
        char n[48];
        snprintf(n, sizeof n, "op.%s.%02x.%s", fam[f].name, op, kind[k]);
        shot(c, n, dp, W, H);
        free_pic(c, d);
        xc_simple(c, 54, dp);
      }
  uint32_t dp = noise_pixmap(c, 32, 44), d = picture(c, dp, f_argb, 0, NULL);
  for (int i = 0; i < 6; i++) {   /* FillRectangles */
    static const int ops[] = {1, 3, 12, 9, 0, 11};
    rq_begin(c, R.op, 26);
    rq8(c, (uint32_t)ops[i]);
    rqpad(c);
    rq32(c, d);
    rq16(c, 0x4000);
    rq16(c, 0x2000);
    rq16(c, 0x6000);
    rq16(c, 0x8000);
    rq16(c, (uint32_t)(3 + 10 * i));
    rq16(c, 2);
    rq16(c, 9);
    rq16(c, 20);
    rq16(c, (uint32_t)(3 + 10 * i));
    rq16(c, (uint32_t)-5);
    rq16(c, 5);
    rq16(c, 10);
    rq_send(c);
  }
  shot(c, "fill", dp, W, H);
  uint32_t so = solid(c, 0x80402010);
  composite(c, 3, so, 0, d, 0, 0, 0, 0, -5, 4, 40, 9);
  composite(c, 3, so, mm, d, 0, 0, 3, 3, 20, 10, 40, 19);
  composite(c, 3, so, mca, d, 0, 0, 7, 3, 30, 3, 40, 19);
  shot(c, "solid", dp, W, H);
  CHECK("render.ops", xt_clean(c), "errors");
}

static void t_sampling(xc *c) {
  static const char *rep[] = {"none", "normal", "pad", "reflect"};
  static const struct {
    const char *name;
    double m[9];
  } tr[] = {
    {"shift", {1, 0, 7, 0, 1, -3, 0, 0, 1}},          {"shiftfrac", {1, 0, 0.3, 0, 1, 0.75, 0, 0, 1}},
    {"half", {0.5, 0, 0, 0, 0.5, 0, 0, 0, 1}},        {"third", {0.333, 0, -4, 0, 0.27, 2, 0, 0, 1}},
    {"shrink", {2.5, 0, 0, 0, 1.75, 0, 0, 0, 1}},     {"rotate", {0.866, -0.5, 6, 0.5, 0.866, -10, 0, 0, 1}},
    {"flip", {-1, 0, 64, 0, -1, 32, 0, 0, 1}},        {"perspective", {1, 0.1, 10, 0, 1, 6, 0.004, 0.003, 1}},
  };
  uint32_t sp = noise_pixmap(c, 32, 55);
  /* smooth content too: bilinear differences would hide in noise */
  static uint32_t px[24 * 24];
  for (int y = 0; y < 24; y++)
    for (int x = 0; x < 24; x++)
      px[y * 24 + x] = 0xff000000u | (uint32_t)(x * 10) << 16 | (uint32_t)(y * 10) << 8 | (uint32_t)((x + y) * 5);
  uint32_t sm = xt_pixmap(c, 24, 24, 24);
  xt_put(c, sm, 24, px, 24, 24);
  for (int k = 0; k < 2; k++)
    for (uint32_t r = 0; r < 4; r++) {
      uint32_t s = picture(c, k ? sm : sp, k ? f_rgb : f_argb, 1, &r);
      for (int f = 0; f < 2; f++) {
        filter(c, s, f ? "bilinear" : "nearest", 0, NULL);
        static const double id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        for (size_t t = 0; t <= sizeof tr / sizeof tr[0]; t++) {
          transform(c, s, t ? tr[t - 1].m : id);
          uint32_t dp = xt_pixmap(c, 32, W, H), d = picture(c, dp, f_argb, 0, NULL);
          xt_fill(c, dp, 0xff808080, 0, 0, W, H);
          composite(c, 1, s, 0, d, -9, -5, 0, 0, 0, 0, W, H);
          char n[48];
          snprintf(n, sizeof n, "sample.%s.%s.%s.%s", k ? "smooth" : "noise", rep[r], f ? "bilinear" : "nearest",
                   t ? tr[t - 1].name : "identity");
          shot(c, n, dp, W, H);
          free_pic(c, d);
          xc_simple(c, 54, dp);
        }
      }
      free_pic(c, s);
    }
  static const double blur[11] = {3, 3, 0.0625, 0.125, 0.0625, 0.125, 0.25, 0.125, 0.0625, 0.125, 0.0625};
  uint32_t s = picture(c, sp, f_argb, 0, NULL), dp = xt_pixmap(c, 32, W, H), d = picture(c, dp, f_argb, 0, NULL);
  if (!c->msb) {   /* the reference does not swap the parameters */
    filter(c, s, "convolution", 11, blur);
    composite(c, 1, s, 0, d, 0, 0, 0, 0, 0, 0, W, H);
    shot(c, "sample.convolution", dp, W, H);
  }
  /* an a1 mask and destination */
  uint32_t a1 = xt_pixmap(c, 1, W, H);
  uint32_t p1 = picture(c, a1, f_a1, 0, NULL), so = solid(c, 0xc0803010);
  xt_fill(c, a1, 0, 0, 0, W, H);
  for (int i = 0; i < 9; i++)
    xt_fill(c, a1, 1, i * 7, i * 3, i + 1, 9);
  xt_fill(c, dp, 0xff102030, 0, 0, W, H);
  composite(c, 3, so, p1, d, 0, 0, 0, 0, 0, 0, W, H);
  shot(c, "mask.a1", dp, W, H);
  composite(c, 1, s, 0, p1, 0, 0, 0, 0, 0, 0, W, H);
  shot(c, "store.a1", a1, W, H);
  CHECK("render.sampling", xt_clean(c), "errors");
}

/* the a4 format, which the reference server does not offer: exact values */
static void t_a4(xc *c) {
  if (!f_a4)
    return;
  uint32_t a4 = xt_pixmap(c, 4, 16, 4), dp = xt_pixmap(c, 32, 16, 4);
  uint32_t p4 = picture(c, a4, f_a4, 0, NULL), d = picture(c, dp, f_argb, 0, NULL), so = solid(c, 0xffffffff);
  for (int i = 0; i < 16; i++)
    xt_fill(c, a4, (uint32_t)i, i, 0, 1, 4);
  xt_fill(c, dp, 0, 0, 0, 16, 4);
  composite(c, 1, so, p4, d, 0, 0, 0, 0, 0, 0, 16, 4);
  uint32_t *px = xt_get(c, dp, 0, 0, 16, 4);
  int bad = 0;
  for (int i = 0; i < 64 && px; i++)
    bad += px[i] != (uint32_t)(i % 16) * 0x11111111u;
  CHECK("render.a4.mask", px && !bad, "%d pixels wrong", bad);
  free(px);
  free_pic(c, so);
  so = solid(c, 0x33000000);
  composite(c, 12, so, 0, p4, 0, 0, 0, 0, 0, 0, 16, 4);
  px = xt_get(c, a4, 0, 0, 16, 4);
  bad = 0;
  for (int i = 0; i < 64 && px; i++)
    bad += px[i] != (uint32_t)(i % 16 + 3 > 15 ? 15 : i % 16 + 3);
  CHECK("render.a4.store", px && !bad, "%d pixels wrong", bad);
  free(px);
  CHECK("render.a4", xt_clean(c), "errors");
}

static uint32_t gradient(xc *c, int minor, const double *g, int ng, int nstops, const double *st, const uint32_t *col) {
  uint32_t p = xc_id(c);
  rq_begin(c, R.op, (uint8_t)minor);
  rq32(c, p);
  for (int i = 0; i < ng; i++)
    rq32(c, (uint32_t)(int32_t)(g[i] * 65536));
  rq32(c, (uint32_t)nstops);
  for (int i = 0; i < nstops; i++)
    rq32(c, (uint32_t)(int32_t)(st[i] * 65536));
  for (int i = 0; i < nstops; i++) {
    rq16(c, (col[i] >> 16 & 255) * 257);
    rq16(c, (col[i] >> 8 & 255) * 257);
    rq16(c, (col[i] & 255) * 257);
    rq16(c, (col[i] >> 24) * 257);
  }
  rq_send(c);
  return p;
}

static void t_gradients(xc *c) {
  static const char *rep[] = {"none", "normal", "pad", "reflect"};
  static const struct {
    const char *name;
    int minor, n;
    double g[6];
  } gr[] = {
    {"linear.h", 34, 4, {10, 0, 50, 0}},      {"linear.v", 34, 4, {0, 5, 0, 27}},
    {"linear.d", 34, 4, {12, 4, 45, 28}},     {"radial.in", 35, 6, {30, 16, 34, 15, 3, 14}},
    {"radial.zero", 35, 6, {32, 16, 32, 16, 0, 15}}, {"radial.cone", 35, 6, {12, 16, 48, 16, 4, 9}},
    {"radial.same", 35, 6, {20, 16, 40, 16, 8, 8}},  {"conical", 36, 3, {30, 15, 40}},
  };
  static const double st[3][4] = {{0, 1}, {0, 0.3, 0.3, 1}, {0.2, 0.5, 0.8}};
  static const uint32_t col[3][4] = {{0xffff0000, 0xff0000ff}, {0xff00ff00, 0x40ffffff, 0xff102030, 0x00ff00ff},
                                     {0x80ff8000, 0xffffff00, 0xff00ffff}};
  static const int ns[3] = {2, 4, 3};
  static const double rot[9] = {0.9, -0.3, 5, 0.3, 1.1, -7, 0, 0, 1};
  for (size_t g = 0; g < sizeof gr / sizeof gr[0]; g++)
    for (int k = 0; k < 3; k++)
      for (uint32_t r = 0; r < 4; r++)
        for (int t = 0; t < 2; t++) {
          uint32_t s = gradient(c, gr[g].minor, gr[g].g, gr[g].n, ns[k], st[k], col[k]);
          change(c, s, 0, r);
          if (t)
            transform(c, s, rot);
          uint32_t dp = xt_pixmap(c, 32, W, H), d = picture(c, dp, f_argb, 0, NULL);
          composite(c, 1, s, 0, d, 0, 0, 0, 0, 0, 0, W, H);
          char n[48];
          snprintf(n, sizeof n, "grad.%s.%d.%s%s", gr[g].name, k, rep[r], t ? ".rot" : "");
          shot(c, n, dp, W, H);
          free_pic(c, d);
          free_pic(c, s);
          xc_simple(c, 54, dp);
        }
  CHECK("render.gradients", xt_clean(c), "errors");
}

static void poly_begin(xc *c, int minor, int op, uint32_t s, uint32_t d, uint32_t fmt, int sx, int sy) {
  rq_begin(c, R.op, (uint8_t)minor);
  rq8(c, (uint32_t)op);
  rqpad(c);
  rq32(c, s);
  rq32(c, d);
  rq32(c, fmt);
  rq16(c, (uint32_t)sx);
  rq16(c, (uint32_t)sy);
}
static void fx(xc *c, double v) { rq32(c, (uint32_t)(int32_t)(v * 65536)); }

static void t_polygons(xc *c) {
  static const double tz[4][10] = {
    /* top bottom left(x1 y1 x2 y2) right(x1 y1 x2 y2) */
    {3.3, 28.7, 10.2, 3.3, 4.1, 28.7, 20.5, 3.3, 31.9, 28.7},
    {5, 20, 30, 0, 30, 30, 45, 0, 45, 30},
    {2.5, 25.25, 50, 1, 44, 30, 55.5, 1, 63.25, 30},
    {10.1, 10.6, 2, 10, 2, 11, 62, 10, 62, 11},
  };
  static const double tri[6][2] = {{8.5, 2.2}, {60.1, 14.7}, {20.3, 30.9}, {3, 3}, {3, 29}, {12.5, 15.5}};
  static const double strip[6][2] = {{5, 5}, {10, 25}, {22, 4}, {30, 27}, {44, 6}, {58, 29}};
  uint32_t sp = noise_pixmap(c, 32, 66), one = 1, s = picture(c, sp, f_argb, 1, &one), so = solid(c, 0xffd04020);
  uint32_t fm[4] = {f_a8, f_a4, f_a1, 0};
  static const char *fn[] = {"a8", "a4", "a1", "none"};
  static const int ops[] = {3, 1, 12, 5};
  for (int f = 0; f < 4; f++)
    for (int o = 0; o < 4 && f != 1; o++)   /* a4: see t_a4 */
      for (int k = 0; k < 5; k++) {   /* trapezoids, triangles, strip, fan, smooth trapezoids without a mask format */
        if (k == 4 && fm[f])
          continue;
        uint32_t dp = noise_pixmap(c, 32, 77), d = picture(c, dp, f_argb, 0, NULL);
        if (k == 4 || (k == 3 && !fm[f]))
          change(c, d, 9, 1);
        poly_begin(c, k == 4 ? 10 : 10 + k, ops[o], o & 1 ? s : so, d, fm[f], 3, 2);
        if (k == 0 || k == 4)
          for (int i = 0; i < 40; i++)
            fx(c, tz[i / 10][i % 10]);
        else
          for (int i = 0; i < 6; i++) {
            fx(c, k == 1 ? tri[i][0] : strip[i][0]);
            fx(c, k == 1 ? tri[i][1] : strip[i][1]);
          }
        rq_send(c);
        static const char *kn[] = {"traps", "tris", "strip", "fan", "traps.smooth"};
        char n[48];
        snprintf(n, sizeof n, "poly.%s.%s.op%d", kn[k], fn[f], ops[o]);
        shot(c, n, dp, W, H);
        free_pic(c, d);
        xc_simple(c, 54, dp);
      }
  /* many random triangles, and AddTraps */
  uint32_t dp = xt_pixmap(c, 32, W, H), d = picture(c, dp, f_argb, 0, NULL);
  rnd = 4242;
  for (int f = 0; f < 3; f += 2) {
    xt_fill(c, dp, 0xff000000, 0, 0, W, H);
    for (int t = 0; t < 12; t++) {
      poly_begin(c, 11, 3, so, d, fm[f], 0, 0);
      for (int i = 0; i < 6; i++)
        rq32(c, rand32() % ((i & 1 ? H + 8u : W + 8u) << 16) - (4u << 16));
      rq_send(c);
    }
    char n[48];
    snprintf(n, sizeof n, "poly.random.%s", fn[f]);
    shot(c, n, dp, W, H);
  }
  uint32_t a8 = xt_pixmap(c, 8, W, H), p8 = picture(c, a8, f_a8, 0, NULL);
  xt_fill(c, a8, 0x20, 0, 0, W, H);
  rq_begin(c, R.op, 32);
  rq32(c, p8);
  rq16(c, 2);
  rq16(c, 1);
  static const double at[2][6] = {{10.5, 30, 2.2, 3, 40.7, 20.1}, {20, 40.3, 15, 25, 60, 28.5}};
  for (int i = 0; i < 12; i++)
    fx(c, at[i / 6][i % 6]);
  rq_send(c);
  shot(c, "poly.addtraps", a8, W, H);
  CHECK("render.polygons", xt_clean(c), "errors");
}

/* a glyph set with glyphs 1..8 of varied size, ids also at base + 1..8 */
static uint32_t glyphset(xc *c, uint32_t fmt, int depth, uint32_t base) {
  uint32_t gs = xc_id(c);
  rq_begin(c, R.op, 17);
  rq32(c, gs);
  rq32(c, fmt);
  rq_send(c);
  rq_begin(c, R.op, 20);
  rq32(c, gs);
  rq32(c, 8);
  for (uint32_t i = 1; i <= 8; i++)
    rq32(c, base + i);
  for (int i = 1; i <= 8; i++) {
    rq16(c, (uint32_t)(4 + i));
    rq16(c, (uint32_t)(5 + i % 4));
    rq16(c, (uint32_t)(i % 3 - 1));
    rq16(c, (uint32_t)(4 + i % 4));
    rq16(c, (uint32_t)(3 + i));
    rq16(c, (uint32_t)(i == 5));
  }
  rnd = 99;
  for (int i = 1; i <= 8; i++) {
    int w = 4 + i, h = 5 + i % 4, bpp = depth == 1 ? 1 : depth == 8 ? 8 : 32;
    int stride = (w * bpp + 31) / 32 * 4;
    for (int y = 0; y < h * stride; y++) {
      uint32_t v = rand32() >> 9 & 255;
      rq8(c, i == 3 ? 255 : v);
    }
  }
  rq_send(c);
  return gs;
}

static void t_glyphs(xc *c) {
  uint32_t set[3] = {glyphset(c, f_a8, 8, 0), glyphset(c, f_a1, 1, 0), glyphset(c, f_argb, 32, 0)};
  uint32_t big = glyphset(c, f_a8, 8, 70000);
  uint32_t mf[4] = {f_a8, f_a1, f_argb, 0};
  static const char *sn[] = {"a8", "a1", "argb"}, *mn[] = {"a8", "a1", "argb", "none"};
  uint32_t sp = noise_pixmap(c, 32, 88), one = 1, noisep = picture(c, sp, f_argb, 1, &one), so = solid(c, 0xff203080);
  uint32_t half = solid(c, 0x80400000);
  static const int ops[] = {3, 12, 5};
  for (int g = 0; g < 3; g++)
    for (int m = 0; m < 4; m++)
      for (int o = 0; o < 3; o++) {
        uint32_t dp = noise_pixmap(c, 24, 99), d = picture(c, dp, f_rgb, 0, NULL);
        rq_begin(c, R.op, 23);
        rq8(c, (uint32_t)ops[o]);
        rqpad(c);
        rq32(c, o == 1 ? half : g == 0 && m == 0 ? so : noisep);
        rq32(c, d);
        rq32(c, mf[m]);
        rq32(c, set[g]);
        rq16(c, 3);
        rq16(c, 4);
        rq8(c, 5);          /* 5 glyphs from (6, 12) */
        rqpad(c);
        rq16(c, 6);
        rq16(c, 12);
        rqbytes(c, "\1\2\3\4\5", 5);
        rqpad(c);
        rq8(c, 3);
        rqpad(c);
        rq16(c, (uint32_t)-30);
        rq16(c, 12);
        rqbytes(c, "\6\7\10", 3);
        rqpad(c);
        rq8(c, 255);        /* another set */
        rqpad(c);
        rq32(c, 0);
        rq32(c, set[0]);
        rq8(c, 2);
        rqpad(c);
        rq16(c, (uint32_t)-4);
        rq16(c, (uint32_t)-6);
        rqbytes(c, "\3\1", 2);
        rq_send(c);
        char n[48];
        snprintf(n, sizeof n, "glyphs.%s.%s.op%d", sn[g], mn[m], ops[o]);
        shot(c, n, dp, W, H);
        free_pic(c, d);
        xc_simple(c, 54, dp);
      }
  /* 16- and 32-bit ids */
  uint32_t dp = xt_pixmap(c, 24, W, H), d = picture(c, dp, f_rgb, 0, NULL);
  xt_fill(c, dp, 0xffffff, 0, 0, W, H);
  for (int k = 0; k < 2; k++) {
    rq_begin(c, R.op, (uint8_t)(24 + k));
    rq8(c, 3);
    rqpad(c);
    rq32(c, so);
    rq32(c, d);
    rq32(c, f_a8);
    rq32(c, k ? big : set[0]);
    rq32(c, 0);
    rq8(c, 3);
    rqpad(c);
    rq16(c, 5);
    rq16(c, (uint32_t)(10 + 12 * k));
    for (uint32_t i = 2; i < 5; i++) {
      if (k)
        rq32(c, 70000 + i);
      else
        rq16(c, i);
    }
    rq_send(c);
  }
  shot(c, "glyphs.ids", dp, W, H);
  CHECK("render.glyphs", xt_clean(c), "errors");
  uint32_t ref = xc_id(c);
  rq_begin(c, R.op, 18);
  rq32(c, ref);
  rq32(c, set[0]);
  rq_send(c);
  rq_begin(c, R.op, 19);
  rq32(c, set[0]);
  rq_send(c);
  rq_begin(c, R.op, 22);
  rq32(c, ref);
  rq32(c, 3);
  rq_send(c);
  CHECK("render.glyphs.reference", xt_clean(c), "a referenced glyph set went away");
  rq_begin(c, R.op, 22);
  rq32(c, ref);
  rq32(c, 3);
  rq_send(c);
  CHECK("render.err.glyph", xt_err(c, c->seq) == R.error + 4, "no BadGlyph");
  rq_begin(c, R.op, 22);
  rq32(c, set[0]);
  rq_send(c);
  CHECK("render.err.glyphset", xt_err(c, c->seq) == R.error + 3, "no BadGlyphSet");
}

static void t_clips(xc *c) {
  uint32_t dp = noise_pixmap(c, 32, 12), d = picture(c, dp, f_argb, 0, NULL), so = solid(c, 0x90902010);
  uint32_t sp = noise_pixmap(c, 32, 13), s = picture(c, sp, f_argb, 0, NULL);
  static const int16_t rc[] = {5, 4, 20, 10, 15, 8, 30, 20, 50, 0, 6, 32};
  rq_begin(c, R.op, 6);
  rq32(c, d);
  rq16(c, 2);
  rq16(c, (uint32_t)-1);
  for (int i = 0; i < 12; i++)
    rq16(c, (uint32_t)rc[i]);
  rq_send(c);
  composite(c, 3, so, 0, d, 0, 0, 0, 0, 0, 0, W, H);
  shot(c, "clip.rects", dp, W, H);
  uint32_t bm = xt_pixmap(c, 1, W, H);
  xt_fill(c, bm, 0, 0, 0, W, H);
  xt_fill(c, bm, 1, 4, 4, 40, 7);
  xt_fill(c, bm, 1, 30, 9, 9, 18);
  change(c, d, 6, bm);
  change(c, d, 4, 7);
  change(c, d, 5, 1);
  composite(c, 1, s, 0, d, 0, 0, 0, 0, 0, 0, W, H);
  shot(c, "clip.mask", dp, W, H);
  change(c, d, 6, 0);
  /* the source's clip has no effect */
  change(c, s, 6, bm);
  composite(c, 1, s, 0, d, 3, 2, 0, 0, 8, 5, W, H);
  shot(c, "clip.source", dp, W, H);
  change(c, s, 6, 0);
  /* a window with a child: ClipByChildren and IncludeInferiors */
  uint32_t w = xc_id(c), k = xc_id(c), v[] = {0x204060, 1}, kv[] = {0xc0c000};
  xc_create_window(c, w, c->root, 20, 20, W, H, 0, 1, 0x2 | 0x200, v);
  xc_create_window(c, k, w, 20, 8, 15, 12, 1, 1, 0x2, kv);
  xc_simple(c, 8, k);
  xc_simple(c, 8, w);
  uint32_t wp = picture(c, w, f_rgb, 0, NULL), one = 1, wi = picture(c, w, f_rgb, 1u << 8, &one);
  composite(c, 3, so, 0, wp, 0, 0, 0, 0, 5, 5, 40, 12);
  composite(c, 3, so, 0, wi, 0, 0, 0, 0, 10, 12, 40, 12);
  uint32_t ip = xt_pixmap(c, 24, W, H), ig = picture(c, ip, f_rgb, 0, NULL);
  composite(c, 1, wi, 0, ig, 0, 0, 0, 0, 0, 0, W, H);
  shot(c, "clip.window.source", ip, W, H);
  /* what GetImage shows of the window excludes nothing: children are there */
  shot(c, "clip.window", w, W, H);
  /* copying within a picture */
  composite(c, 1, d, 0, d, 0, 0, 0, 0, 0, 7, W, H - 7);
  CHECK("render.clip", xt_clean(c), "errors");
  xc_simple(c, 4, w);
  composite(c, 3, so, 0, wp, 0, 0, 0, 0, 5, 5, 40, 12);
  CHECK("render.window.gone", xt_err(c, c->seq) == R.error + 1, "the picture survived its window");
}

static void t_cursors(xc *c) {
  static uint32_t px[16 * 16];
  for (int i = 0; i < 256; i++)
    px[i] = (uint32_t)(i / 16 + i % 16) * 8 * 0x01010101u;
  uint32_t pm = xt_pixmap(c, 32, 16, 16), cu[3];
  xt_put(c, pm, 32, px, 16, 16);
  uint32_t p = picture(c, pm, f_argb, 0, NULL);
  for (int i = 0; i < 2; i++) {
    cu[i] = xc_id(c);
    rq_begin(c, R.op, 27);
    rq32(c, cu[i]);
    rq32(c, p);
    rq16(c, 3);
    rq16(c, (uint32_t)(4 + i));
    rq_send(c);
  }
  cu[2] = xc_id(c);
  rq_begin(c, R.op, 31);
  rq32(c, cu[2]);
  rq32(c, cu[0]);
  rq32(c, 100);
  rq32(c, cu[1]);
  rq32(c, 100);
  rq_send(c);
  uint32_t w = xc_id(c), v[] = {0, 1, cu[2]};
  xc_create_window(c, w, c->root, 20, 20, W, H, 0, 1, 0x2 | 0x200 | 0x4000, v);
  xc_simple(c, 8, w);
  for (int i = 0; i < 3; i++)
    xc_simple(c, 95, cu[i]);
  CHECK("render.cursors", xt_clean(c), "errors");
  rq_begin(c, R.op, 27);
  rq32(c, xc_id(c));
  rq32(c, p);
  rq16(c, 17);
  rq16(c, 0);
  rq_send(c);
  CHECK("render.err.hotspot", xt_err(c, c->seq) == 8, "no BadMatch");
  xc_simple(c, 4, w);
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  if (argc == 5 && !strcmp(argv[1], "cmp"))
    return compare(argv[2], argv[3], atoi(argv[4]));
  xc *c = calloc(1, sizeof *c);
  if (!c || xc_open(c, argc > 1 && argv[1][0] == 'B') != 0) {
    printf("FAIL connect: cannot connect to the X display\n");
    return 1;
  }
  is_bx = strncmp(c->vendor, "BX", 2) == 0;
  if (!xt_ext(c, "RENDER", &R)) {
    printf("FAIL no RENDER\n");
    return 1;
  }
  if (argc > 2)
    img = fopen(argv[2], "wb");
  t_queries(c);
  t_errors(c);
  t_ops(c);
  t_sampling(c);
  t_a4(c);
  t_gradients(c);
  t_polygons(c);
  t_glyphs(c);
  t_clips(c);
  t_cursors(c);
  if (img)
    fclose(img);
  printf("render: %d passed, %d failed\n", npass, nfail);
  return nfail ? 1 : 0;
}
