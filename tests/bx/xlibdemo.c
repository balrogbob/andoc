/* xlibdemo.c - an ordinary Xlib program for tests/bx/xlib.sh: core drawing,
 * RENDER, MIT-SHM, keyboard, properties, events and errors through the real
 * libX11/libXext/libXrender.
 *   xlibdemo OUT.ppm               draws and saves the picture
 *   xlibdemo --compare A.ppm B.ppm  at most 1 per channel may differ */
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/shape.h>
#include <X11/keysym.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>

#define W 480
#define H 360

static int errors, last_error;
static int on_error(Display *d, XErrorEvent *e) {
  (void)d;
  errors++;
  last_error = e->error_code;
  return 0;
}

static int compare(const char *a, const char *b) {
  FILE *f = fopen(a, "rb"), *g = fopen(b, "rb");
  if (!f || !g)
    return printf("compare: cannot open the pictures\n"), 1;
  long n = 0, off = 0, bad = 0, max = 0;
  int x, y;
  while (x = getc(f), y = getc(g), x != EOF && y != EOF) {
    long k = labs((long)x - y);
    off += k != 0;
    bad += k > 1;
    max = k > max ? k : max;
    n++;
  }
  int same_size = x == y;
  fclose(f);
  fclose(g);
  printf("xlibdemo pictures: %ld bytes, %ld differ, %ld by more than 1, largest difference %ld\n", n, off, bad, max);
  return bad || !same_size || n < W * H * 3;
}

static void core(Display *d, Drawable w, GC gc) {
  XSetForeground(d, gc, 0xf4f1e8);
  XFillRectangle(d, w, gc, 0, 0, W, H);
  static const unsigned long col[] = {0xc0392b, 0x2980b9, 0x27ae60, 0xf39c12};
  for (int i = 0; i < 4; i++) {
    XSetForeground(d, gc, col[i]);
    XFillRectangle(d, w, gc, 10 + i * 28, 10, 24, 40);
    XDrawRectangle(d, w, gc, 10 + i * 28, 56, 23, 20);
    XDrawLine(d, w, gc, 10 + i * 28, 84, 33 + i * 28, 100);
  }
  XPoint star[5];
  for (int i = 0; i < 5; i++) {
    star[i].x = (short)(170 + 40 * sin(i * 4 * 3.14159265358979 / 5));
    star[i].y = (short)(55 - 40 * cos(i * 4 * 3.14159265358979 / 5));
  }
  XSetForeground(d, gc, 0x8e44ad);
  XSetFillRule(d, gc, WindingRule);
  XFillPolygon(d, w, gc, star, 5, Complex, CoordModeOrigin);
  static char bits[] = {0x55, (char)0xaa, 0x55, (char)0xaa, 0x55, (char)0xaa, 0x55, (char)0xaa};
  Pixmap st = XCreateBitmapFromData(d, w, bits, 8, 8);
  XSetStipple(d, gc, st);
  XSetFillStyle(d, gc, FillStippled);
  XFillRectangle(d, w, gc, 220, 10, 60, 90);
  XSetFillStyle(d, gc, FillSolid);
  XFreePixmap(d, st);
  XSetFunction(d, gc, GXxor);
  XSetForeground(d, gc, 0xffffff);
  XFillRectangle(d, w, gc, 240, 30, 60, 50);
  XSetFunction(d, gc, GXcopy);
}

static void render(Display *d, Window w, Visual *v) {
  int ev, er, major, minor;
  if (!XRenderQueryExtension(d, &ev, &er) || !XRenderQueryVersion(d, &major, &minor)) {
    printf("no RENDER\n");
    return;
  }
  printf("render %d.%d\n", major, minor >= 10 ? 10 : minor);
  XRenderPictFormat *wf = XRenderFindVisualFormat(d, v), *argb = XRenderFindStandardFormat(d, PictStandardARGB32),
                    *a8 = XRenderFindStandardFormat(d, PictStandardA8);
  if (!wf || !argb || !a8) {
    printf("render formats missing\n");
    return;
  }
  Picture dst = XRenderCreatePicture(d, w, wf, 0, NULL);
  /* translucent rectangles */
  XRenderColor red = {0x8000, 0, 0, 0x8000}, blue = {0, 0, 0x8000, 0x8000};
  XRenderFillRectangle(d, PictOpOver, dst, &red, 20, 120, 80, 60);
  XRenderFillRectangle(d, PictOpOver, dst, &blue, 60, 150, 80, 60);
  /* a gradient through a round mask of our own */
  XLinearGradient lg = {{XDoubleToFixed(0), XDoubleToFixed(0)}, {XDoubleToFixed(100), XDoubleToFixed(100)}};
  XFixed stops[2] = {0, 65536};
  XRenderColor cs[2] = {{0xffff, 0xcccc, 0, 0xffff}, {0, 0x6666, 0x9999, 0xffff}};
  Picture grad = XRenderCreateLinearGradient(d, &lg, stops, cs, 2);
  Pixmap mp = XCreatePixmap(d, w, 100, 100, 8);
  static char mask[104 * 100];
  for (int y = 0; y < 100; y++)
    for (int x = 0; x < 100; x++) {
      double r = 48.5 - sqrt((x - 49.5) * (x - 49.5) + (y - 49.5) * (y - 49.5));
      mask[y * 104 + x] = (char)(r <= 0 ? 0 : r >= 1 ? 255 : (int)(r * 255));
    }
  GC mgc = XCreateGC(d, mp, 0, NULL);
  XImage *mi = XCreateImage(d, v, 8, ZPixmap, 0, mask, 100, 100, 32, 104);
  XPutImage(d, mp, mgc, mi, 0, 0, 0, 0, 100, 100);
  mi->data = NULL;
  XDestroyImage(mi);
  XFreeGC(d, mgc);
  Picture mpic = XRenderCreatePicture(d, mp, a8, 0, NULL);
  XRenderComposite(d, PictOpOver, grad, mpic, dst, 0, 0, 0, 0, 160, 115, 100, 100);
  /* the mask scaled up, bilinear, as a black shadow */
  XTransform t = {{{XDoubleToFixed(0.5), 0, 0}, {0, XDoubleToFixed(0.5), 0}, {0, 0, XDoubleToFixed(1)}}};
  XRenderSetPictureTransform(d, mpic, &t);
  XRenderSetPictureFilter(d, mpic, FilterBilinear, NULL, 0);
  XRenderColor half = {0, 0, 0, 0x6000};
  Picture black = XRenderCreateSolidFill(d, &half);
  XRenderComposite(d, PictOpOver, black, mpic, dst, 0, 0, 0, 0, 270, 110, 200, 200);
  /* glyphs: a small font of blocks */
  GlyphSet gs = XRenderCreateGlyphSet(d, a8);
  for (Glyph g = 1; g <= 4; g++) {
    XGlyphInfo gi = {8, 10, 0, 10, 10, 0};
    char im[80];
    for (int y = 0; y < 10; y++)
      for (int x = 0; x < 8; x++)
        im[y * 8 + x] = (char)(((x + y * (int)g) % 5) * 63);
    XRenderAddGlyphs(d, gs, &g, &gi, 1, im, sizeof im);
  }
  XRenderColor ink = {0x1111, 0x2222, 0x6666, 0xffff};
  Picture ip = XRenderCreateSolidFill(d, &ink);
  char text[40];
  for (int i = 0; i < 40; i++)
    text[i] = (char)(1 + i % 4);
  XRenderCompositeString8(d, PictOpOver, ip, dst, a8, gs, 0, 0, 20, 240, text, 40);
  /* trapezoids with antialiased edges */
  XTrapezoid tz = {XDoubleToFixed(250), XDoubleToFixed(300),
                   {{XDoubleToFixed(40), XDoubleToFixed(250)}, {XDoubleToFixed(20), XDoubleToFixed(300)}},
                   {{XDoubleToFixed(90), XDoubleToFixed(250)}, {XDoubleToFixed(130), XDoubleToFixed(300)}}};
  XRenderCompositeTrapezoids(d, PictOpOver, ip, dst, a8, 0, 0, &tz, 1);
  XRenderFreeGlyphSet(d, gs);
  XRenderFreePicture(d, ip);
  XRenderFreePicture(d, black);
  XRenderFreePicture(d, mpic);
  XRenderFreePicture(d, grad);
  XRenderFreePicture(d, dst);
  XFreePixmap(d, mp);
}

static void shm(Display *d, Window w, GC gc, Visual *v, int depth) {
  int major, minor;
  Bool pix;
  if (!XShmQueryVersion(d, &major, &minor, &pix)) {
    printf("no MIT-SHM\n");
    return;
  }
  XShmSegmentInfo si;
  XImage *im = XShmCreateImage(d, v, (unsigned)depth, ZPixmap, NULL, &si, 120, 90);
  si.shmid = shmget(IPC_PRIVATE, (size_t)(im->bytes_per_line * im->height), IPC_CREAT | 0600);
  si.shmaddr = im->data = shmat(si.shmid, NULL, 0);
  si.readOnly = False;
  XShmAttach(d, &si);
  XSync(d, False);
  shmctl(si.shmid, IPC_RMID, NULL);
  for (int y = 0; y < 90; y++)
    for (int x = 0; x < 120; x++)
      XPutPixel(im, x, y, (unsigned long)(x * 2) << 16 | (unsigned long)(y * 2) << 8 | (unsigned long)((x ^ y) & 0xff));
  XShmPutImage(d, w, gc, im, 0, 0, 150, 255, 120, 90, True);
  XEvent e;
  int type = XShmGetEventBase(d) + ShmCompletion;
  do
    XNextEvent(d, &e);
  while (e.type != type);
  memset(im->data, 0, (size_t)(im->bytes_per_line * im->height));
  int ok = XShmGetImage(d, w, im, 150, 255, AllPlanes);
  printf("shm completion, read back %d: %06lx %06lx\n", ok, XGetPixel(im, 5, 7) & 0xffffff, XGetPixel(im, 119, 89) & 0xffffff);
  XShmDetach(d, &si);
  XSync(d, False);
  XDestroyImage(im);
  shmdt(si.shmaddr);
}

static void keyboard(Display *d) {
  int op, ev, er, maj = 1, min = 0;
  printf("xkb %d\n", XkbQueryExtension(d, &op, &ev, &er, &maj, &min));
  XkbDescPtr k = XkbGetMap(d, XkbAllMapComponentsMask, XkbUseCoreKbd);
  printf("xkb map %d", k != NULL);
  if (k) {
    printf(", names %d", XkbGetNames(d, XkbAllNamesMask & ~XkbGeometryNameMask, k) == Success);
    printf(", controls %d", XkbGetControls(d, XkbAllControlsMask, k) == Success);
    printf(", compat %d", XkbGetCompatMap(d, XkbAllCompatMask, k) == Success);
    printf(", indicators %d", XkbGetIndicatorMap(d, XkbAllIndicatorsMask, k) == Success);
    XkbFreeKeyboard(k, 0, True);
  }
  XkbStateRec st;
  Bool sup = False;
  printf(", state %d, autorepeat %d\n", XkbGetState(d, XkbUseCoreKbd, &st) == Success, XkbSetDetectableAutoRepeat(d, True, &sup) && sup);
  /* the letters and digits, by keysym and back */
  KeySym want[] = {XK_a, XK_1, XK_Return, XK_F1, XK_Left, XK_space};
  for (int i = 0; i < 6; i++) {
    KeyCode kc = XKeysymToKeycode(d, want[i]);
    printf("key %s: code %d, back %d\n", XKeysymToString(want[i]), kc, XkbKeycodeToKeysym(d, kc, 0, 0) == want[i]);
  }
  XKeyEvent ke;
  memset(&ke, 0, sizeof ke);
  ke.type = KeyPress;
  ke.display = d;
  ke.keycode = XKeysymToKeycode(d, XK_a);
  ke.state = ShiftMask;
  char buf[8] = "";
  KeySym ks = 0;
  int n = XLookupString(&ke, buf, sizeof buf, &ks, NULL);
  printf("shift+a: %d [%.*s] %s\n", n, n, buf, XKeysymToString(ks));
}

int main(int argc, char **argv) {
  if (argc == 4 && !strcmp(argv[1], "--compare"))
    return compare(argv[2], argv[3]);
  setvbuf(stdout, NULL, _IOLBF, 0);
  Display *d = XOpenDisplay(NULL);
  if (!d) {
    printf("cannot open the display %s\n", XDisplayName(NULL));
    return 1;
  }
  XSetErrorHandler(on_error);
  printf("server %s %d\n", ServerVendor(d), VendorRelease(d));
  int s = DefaultScreen(d), depth = DefaultDepth(d, s);
  Visual *v = DefaultVisual(d, s);
  printf("depth %d, bits %d, order %d\n", depth, v->bits_per_rgb, ImageByteOrder(d));
  Window w = XCreateSimpleWindow(d, RootWindow(d, s), 40, 40, W, H, 0, 0, 0xffffff);
  XSelectInput(d, w, ExposureMask | StructureNotifyMask | PropertyChangeMask);
  XStoreName(d, w, "xlibdemo");
  Atom del = XInternAtom(d, "WM_DELETE_WINDOW", False);
  XSetWMProtocols(d, w, &del, 1);
  XSizeHints *sh = XAllocSizeHints();
  sh->flags = PMinSize | PMaxSize;
  sh->min_width = sh->max_width = W;
  sh->min_height = sh->max_height = H;
  XSetWMNormalHints(d, w, sh);
  XFree(sh);
  XMapWindow(d, w);
  XEvent e;
  do
    XNextEvent(d, &e);
  while (e.type != Expose);
  char *name = NULL;
  XFetchName(d, w, &name);
  printf("exposed, name %s\n", name);
  XFree(name);
  /* everything is drawn into a pixmap, then shown, so that other windows do not matter */
  Pixmap p = XCreatePixmap(d, w, W, H, (unsigned)depth);
  GC gc = XCreateGC(d, p, 0, NULL);
  XColor c, x;
  printf("colour %d", XAllocNamedColor(d, DefaultColormap(d, s), "red", &c, &x));
  printf(" %lx\n", c.pixel);
  core(d, p, gc);
  render(d, p, v);
  shm(d, p, gc, v, depth);
  keyboard(d);
  XCopyArea(d, p, w, gc, 0, 0, W, H, 0, 0);
  XSync(d, False);
  int k = errors;
  XFreePixmap(d, 0x1234567);
  XSync(d, False);
  char msg[80];
  XGetErrorText(d, last_error, msg, sizeof msg);
  printf("errors %d, provoked %d: code %d %s\n", k, errors - k, last_error, msg);
  XImage *im = XGetImage(d, p, 0, 0, W, H, AllPlanes, ZPixmap);
  FILE *f = argc > 1 ? fopen(argv[1], "wb") : NULL;
  if (!im || (argc > 1 && !f)) {
    printf("no picture\n");
    return 1;
  }
  if (f) {
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++)
      for (int q = 0; q < W; q++) {
        unsigned long px = XGetPixel(im, q, y);
        putc((int)(px >> 16 & 255), f);
        putc((int)(px >> 8 & 255), f);
        putc((int)(px & 255), f);
      }
    fclose(f);
  }
  XDestroyImage(im);
  XFreeGC(d, gc);
  XFreePixmap(d, p);
  XCloseDisplay(d);
  printf("done\n");
  return 0;
}
