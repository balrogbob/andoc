/* look.c - what other programs see of BX: look.exe show [SECONDS]
 *
 * Shows a shaped 200x150 top-level with an ARGB cursor made with RENDER, the
 * window title "bxlook", then waits. run.sh inspects the window from outside,
 * on the display Wine uses: its shape, a held key and Shift, a click through a hole in it, and the
 * cursor, with "look cursor" built natively, which prints the displayed
 * cursor's size, hot spot and three pixels. */
#include "xtest.h"

static void show(xc *c, int secs) {
  xext r, s;
  if (!xt_ext(c, "RENDER", &r) || !xt_ext(c, "SHAPE", &s)) {
    printf("FAIL no RENDER or SHAPE\n");
    return;
  }
  uint32_t w = xc_id(c), v[] = {0x3060c0, 0x4 | 0x3};
  xc_create_window(c, w, c->root, 100, 100, 200, 150, 0, 1, 0x2 | 0x800, v);
  rq_begin(c, 18, 0);
  rq32(c, w);
  rq32(c, 39);   /* WM_NAME */
  rq32(c, 31);
  rq8(c, 8);
  rqpad(c);
  rq32(c, 6);
  rqbytes(c, "bxlook", 6);
  rq_send(c);
  /* static gravity: the window itself, not its frame, goes to 100,100 */
  uint32_t hints[18] = {4 | 512};
  hints[17] = 10;
  xc_change_property(c, 0, w, 40, 41, 32, hints, 18);
  rq_begin(c, s.op, 1);   /* a frame with a 100x50 hole */
  rq32(c, 0);
  rq32(c, w);
  rq32(c, 0);
  static const int16_t q[] = {0, 0, 200, 50, 0, 50, 50, 50, 150, 50, 50, 50, 0, 100, 200, 50};
  for (int i = 0; i < 16; i++)
    rq16(c, (uint32_t)q[i]);
  rq_send(c);
  /* the cursor: 24x24, left half opaque red, right half half-transparent green */
  rq_begin(c, r.op, 1);
  unsigned char *p = xc_reply(c, rq_send(c));
  uint32_t fmt = 0;
  for (uint32_t i = 0; p && i < x32(c, p + 8); i++)
    if (p[32 + 28 * i + 5] == 32 && x16(c, p + 32 + 28 * i + 22) == 255)
      fmt = x32(c, p + 32 + 28 * i);
  free(p);
  uint32_t pm = xt_pixmap(c, 32, 24, 24), pic = xc_id(c), cu = xc_id(c);
  xt_fill(c, pm, 0xffff0000, 0, 0, 12, 24);
  xt_fill(c, pm, 0x80008000, 12, 0, 12, 24);
  rq_begin(c, r.op, 4);
  rq32(c, pic);
  rq32(c, pm);
  rq32(c, fmt);
  rq32(c, 0);
  rq_send(c);
  rq_begin(c, r.op, 27);
  rq32(c, cu);
  rq32(c, pic);
  rq16(c, 5);
  rq16(c, 7);
  rq_send(c);
  rq_begin(c, 2, 0);
  rq32(c, w);
  rq32(c, 1u << 14);
  rq32(c, cu);
  rq_send(c);
  xc_simple(c, 8, w);
  /* detectable autorepeat, and StateNotify for the modifiers */
  xext k;
  if (xt_ext(c, "XKEYBOARD", &k)) {
    rq_begin(c, k.op, 0);
    rq16(c, 1);
    rq16(c, 0);
    free(xc_reply(c, rq_send(c)));
    rq_begin(c, k.op, 21);
    rq32(c, 0x100);
    rq32(c, 1);
    rq32(c, 1);
    for (int i = 0; i < 3; i++)
      rq32(c, 0);
    free(xc_reply(c, rq_send(c)));
    rq_begin(c, k.op, 1);
    rq16(c, 0x100);
    rq16(c, 4);
    rq32(c, 0);
    rq32(c, 0);
    rq16(c, 1);   /* ModifierState */
    rq16(c, 1);
    rq_send(c);
  }
  CHECK("look.requests", xt_clean(c), "errors");
  int presses = 0;
  double end = xc_now() + secs;
  while (xc_now() < end) {
    unsigned char ev[32];
    if (xc_event(c, 4, ev, 200)) {
      printf("press %d %d\n", (int16_t)x16(c, ev + 24), (int16_t)x16(c, ev + 26));
    }
    while (xc_event(c, 2, ev, 0))
      presses += ev[1] == 38;
    while (xc_event(c, 3, ev, 0))
      if (ev[1] == 38) {
        printf("key a pressed %s, released once\n", presses > 3 ? "repeatedly" : "too few times");
        presses = 0;
      }
    while (xc_event(c, k.event, ev, 0))
      if (ev[1] == 2)
        printf("state %x\n", ev[9]);
  }
}

static void cursor(xc *c) {
  xext f;
  if (!xt_ext(c, "XFIXES", &f))
    return;
  rq_begin(c, f.op, 0);
  rq32(c, 4);
  rq32(c, 0);
  free(xc_reply(c, rq_send(c)));
  rq_begin(c, f.op, 4);
  unsigned char *r = xc_reply(c, rq_send(c));
  int w = r ? x16(c, r + 12) : 0, h = r ? x16(c, r + 14) : 0;
  if (w < 24 || h < 24)
    printf("cursor %dx%d\n", w, h);
  else
    printf("cursor hot %d,%d pixels %08x %08x %08x\n", x16(c, r + 16), x16(c, r + 18), x32(c, r + 32 + 4 * (12 * w + 3)),
           x32(c, r + 32 + 4 * (12 * w + 20)), w > 24 ? x32(c, r + 32 + 4 * (12 * w + 25)) : 0);
  free(r);
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  xc c;
  if (argc < 2 || xc_open(&c, 0) != 0) {
    printf("FAIL connect\n");
    return 1;
  }
  if (!strcmp(argv[1], "cursor"))
    cursor(&c);
  else
    show(&c, argc > 2 ? atoi(argv[2]) : 5);
  return 0;
}
