/* share.c - several processes on one BX (ANDOC_BX=shared).
 *
 * The program starts itself as the other processes; they answer on a pipe.
 * share.exe [frames]: also measures PutImage from a second process. */
#include "xproto.h"
#include <spawn.h>
#include <sys/wait.h>
#include <sys/stat.h>

extern char **environ;
static int npass, nfail;
#define CHECK(name, ok)                                                        \
  do {                                                                         \
    if (ok) {                                                                  \
      npass++;                                                                 \
      printf("ok %s\n", name);                                                 \
    } else {                                                                   \
      nfail++;                                                                 \
      printf("FAIL %s (line %d)\n", name, __LINE__);                           \
    }                                                                          \
    fflush(stdout);                                                            \
  } while (0)

static const char *self;
static char SOCKPATH[64];   /* of the display in DISPLAY */

/* starts this program again; *in, *out: its stdin and stdout */
static pid_t start(const char *role, const char *arg, FILE **in, FILE **out) {
  int a[2], b[2];
  if (pipe(a) || pipe(b))
    return -1;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, a[0], 0);
  posix_spawn_file_actions_adddup2(&fa, b[1], 1);
  int all[4] = {a[0], a[1], b[0], b[1]};
  for (int i = 0; i < 4; i++)
    posix_spawn_file_actions_addclose(&fa, all[i]);
  char *av[] = {(char *)self, (char *)role, (char *)arg, NULL};
  pid_t p;
  int e = posix_spawn(&p, self, &fa, NULL, av, environ);
  posix_spawn_file_actions_destroy(&fa);
  close(a[0]);
  close(b[1]);
  *in = fdopen(a[1], "w");
  *out = fdopen(b[0], "r");
  return e ? -1 : p;
}

static int line_is(FILE *f, const char *want) {
  char l[200] = "";
  if (!fgets(l, sizeof l, f))
    return 0;
  l[strcspn(l, "\r\n")] = 0;
  if (strcmp(l, want))
    printf("  got \"%s\", not \"%s\"\n", l, want);
  return !strcmp(l, want);
}

static void say(FILE *f, const char *s) {
  fprintf(f, "%s\n", s);
  fflush(f);
}

static uint32_t prop32(xc *c, uint32_t w, uint32_t prop) {
  rq_begin(c, 20, 0);
  rq32(c, w);
  rq32(c, prop);
  rq32(c, 0);
  rq32(c, 0);
  rq32(c, 1);
  unsigned char *r = xc_reply(c, rq_send(c));
  uint32_t v = r && r[1] == 32 ? x32(c, r + 32) : 0;
  free(r);
  return v;
}

static void set32(xc *c, uint32_t w, uint32_t prop, uint32_t v) {
  xc_change_property(c, 0, w, prop, 6, 32, &v, 1);
}

/* the second process: works on the first one's window */
static int peer(void) {
  char l[100];
  xc c;
  if (xc_open(&c, 0)) {
    puts("cannot connect");
    return 1;
  }
  uint32_t at = xc_intern(&c, "BX_SHARE_WINDOW", 0);
  uint32_t w = prop32(&c, c.root, at);
  uint32_t mine = xc_id(&c);
  puts(w ? "window found" : "no window");
  puts((mine ^ w) >> 21 ? "own ids" : "same ids");
  uint32_t v[] = {0x00ff00, 1};
  xc_create_window(&c, mine, c.root, 10, 10, 40, 30, 0, 1, 0x2 | 0x200, v);
  xc_simple(&c, 8, mine);
  /* 600x400 of the other's pixmap, out and back */
  uint32_t pm = prop32(&c, w, at);
  uint32_t *px = xc_get_image(&c, pm, 0, 0, 600, 400, NULL);
  int bad = !px;
  for (int i = 0; px && i < 600 * 400; i++)
    bad += (px[i] & 0xffffff) != ((uint32_t)i * 2654435761u & 0xffffff);
  free(px);
  puts(bad ? "image differs" : "image right");
  set32(&c, w, at, mine);
  xc_sync(&c);
  fflush(stdout);
  while (fgets(l, sizeof l, stdin)) {
    if (!strncmp(l, "die", 3))
      _exit(3);   /* no goodbye */
    if (!strncmp(l, "wait", 4)) {
      unsigned char ev[32];
      while (xc_sync(&c) == 0)
        usleep(50000);
      (void)ev;
      puts("server gone");
      fflush(stdout);
      return 0;
    }
  }
  return 0;
}

/* a server that ends without removing its socket */
static int crash(void) {
  xc c;
  int r = xc_open(&c, 0);
  struct stat st;
  puts(r ? "cannot connect" : stat(SOCKPATH, &st) || !S_ISSOCK(st.st_mode) ? "no socket" : "serving");
  fflush(stdout);
  _exit(0);
}

/* serves until told to stop */
static int host(void) {
  char l[100];
  xc c;
  if (xc_open(&c, 0))
    return 1;
  uint32_t at = xc_intern(&c, "BX_SHARE_WINDOW", 0);
  uint32_t w = xc_id(&c), pm = xc_id(&c);
  xc_create_window(&c, w, c.root, 0, 0, 20, 20, 0, 1, 0, NULL);
  set32(&c, c.root, at, w);
  (void)pm;
  xc_sync(&c);
  puts("serving");
  fflush(stdout);
  return fgets(l, sizeof l, stdin) ? 0 : 0;
}

/* one of several that start at once: leaves a property, counts the others' */
static int racer(const char *n) {
  xc c;
  if (xc_open(&c, 0)) {
    puts("cannot connect");
    return 1;
  }
  uint32_t a[4];
  for (int i = 0; i < 4; i++) {
    char nm[20];
    sprintf(nm, "BX_RACER_%d", i);
    a[i] = xc_intern(&c, nm, 0);
  }
  set32(&c, c.root, a[atoi(n)], 1);
  int seen = 0;
  for (int t = 0; t < 200 && seen < 4; t++) {
    seen = 0;
    for (int i = 0; i < 4; i++)
      seen += prop32(&c, c.root, a[i]) == 1;
    if (seen < 4)
      usleep(50000);
  }
  printf("%d\n", seen);
  fflush(stdout);
  char l[20];
  return fgets(l, sizeof l, stdin) ? 0 : 0;   /* the server must stay for the others */
}

static int frames(int n) {
  xc c;
  if (xc_open(&c, 0))
    return 1;
  const int W = 1280, H = 800, BAND = 48;
  uint32_t w = xc_id(&c), gc = xc_id(&c), v[] = {0, 1};
  xc_create_window(&c, w, c.root, 0, 0, W, H, 0, 1, 0x2 | 0x200, v);
  xc_simple(&c, 8, w);
  xc_create_gc(&c, gc, w, 0, NULL);
  unsigned char *img = calloc((size_t)W * BAND, 4);
  double t0 = xc_now();
  for (int f = 0; f < n; f++) {
    for (int y = 0; y < H; y += BAND) {
      int h = H - y < BAND ? H - y : BAND;
      rq_begin(&c, 72, 2);
      rq32(&c, w);
      rq32(&c, gc);
      rq16(&c, (uint32_t)W);
      rq16(&c, (uint32_t)h);
      rq16(&c, 0);
      rq16(&c, (uint32_t)y);
      rq8(&c, 0);
      rq8(&c, 24);
      rq16(&c, 0);
      rqbytes(&c, img, (size_t)W * h * 4);
      rq_send(&c);
    }
    xc_sync(&c);
  }
  double dt = xc_now() - t0;
  printf("PutImage from a second process: %.0f MB/s\n", W * H * 4.0 * n / 1e6 / dt);
  fflush(stdout);
  return 0;
}

int main(int argc, char **argv) {
  self = argv[0];
  const char *d = getenv("DISPLAY");
  snprintf(SOCKPATH, sizeof SOCKPATH, "/tmp/.X11-unix/X%d", d && strchr(d, ':') ? atoi(strchr(d, ':') + 1) : 0);
  if (argc > 1 && !strcmp(argv[1], "peer"))
    return peer();
  if (argc > 1 && !strcmp(argv[1], "crash"))
    return crash();
  if (argc > 1 && !strcmp(argv[1], "host"))
    return host();
  if (argc > 2 && !strcmp(argv[1], "racer"))
    return racer(argv[2]);
  if (argc > 2 && !strcmp(argv[1], "frames"))
    return frames(atoi(argv[2]));
  alarm(90);
  setenv("ANDOC_BX", "shared", 1);
  FILE *in, *out, *in2, *out2;
  int st;
  struct stat sb;

  /* four at once: one of them serves the others */
  {
    FILE *ri[4], *ro[4];
    pid_t p[4];
    static const char *num[] = {"0", "1", "2", "3"};
    int all = 0;
    for (int i = 0; i < 4; i++)
      p[i] = start("racer", num[i], &ri[i], &ro[i]);
    for (int i = 0; i < 4; i++)
      all += line_is(ro[i], "4");
    for (int i = 0; i < 4; i++) {
      say(ri[i], "stop");
      waitpid(p[i], &st, 0);
      fclose(ri[i]);
      fclose(ro[i]);
    }
    CHECK("share.race", all == 4);
    CHECK("share.socket_removed", stat(SOCKPATH, &sb) != 0);
  }

  /* one ends with its server, the other sees it */
  pid_t h = start("host", "", &in, &out);
  CHECK("share.host", line_is(out, "serving"));
  pid_t p = start("peer", "", &in2, &out2);
  CHECK("share.host_window", line_is(out2, "window found") && line_is(out2, "own ids"));
  line_is(out2, "image differs");
  say(in2, "wait");
  say(in, "stop");
  waitpid(h, &st, 0);
  CHECK("share.server_gone", line_is(out2, "server gone"));
  waitpid(p, &st, 0);
  fclose(in);
  fclose(out);
  fclose(in2);
  fclose(out2);

  /* a socket left behind is replaced, in both modes */
  p = start("crash", "", &in, &out);
  CHECK("share.crash", line_is(out, "serving"));
  waitpid(p, &st, 0);
  CHECK("share.left_behind", stat(SOCKPATH, &sb) == 0);
  setenv("ANDOC_BX", "1", 1);
  xc c;
  CHECK("share.plain_after_crash", xc_open(&c, 0) == 0);
  xc_close(&c);
  setenv("ANDOC_BX", "shared", 1);

  /* this process serves */
  CHECK("share.serve", xc_open(&c, 0) == 0 && stat(SOCKPATH, &sb) == 0 && S_ISSOCK(sb.st_mode));
  uint32_t at = xc_intern(&c, "BX_SHARE_WINDOW", 0);
  uint32_t w = xc_id(&c), pm = xc_id(&c), gc = xc_id(&c), v[] = {0xff0000, 1, 0x400000};
  xc_create_window(&c, w, c.root, 100, 100, 60, 40, 0, 1, 0x2 | 0x200 | 0x800, v);
  rq_begin(&c, 53, 24);
  rq32(&c, pm);
  rq32(&c, c.root);
  rq16(&c, 600);
  rq16(&c, 400);
  rq_send(&c);
  xc_create_gc(&c, gc, pm, 0, NULL);
  static uint32_t img[600 * 50];
  for (int y = 0; y < 400; y += 50) {
    for (int i = 0; i < 600 * 50; i++)
      img[i] = (uint32_t)(y * 600 + i) * 2654435761u & 0xffffff;
    rq_begin(&c, 72, 2);
    rq32(&c, pm);
    rq32(&c, gc);
    rq16(&c, 600);
    rq16(&c, 50);
    rq16(&c, 0);
    rq16(&c, (uint32_t)y);
    rq8(&c, 0);
    rq8(&c, 24);
    rq16(&c, 0);
    rqbytes(&c, (unsigned char *)img, sizeof img);
    rq_send(&c);
  }
  set32(&c, w, at, pm);
  set32(&c, c.root, at, w);
  uint32_t em = 0x80000;   /* SubstructureNotify on the root */
  rq_begin(&c, 2, 0);
  rq32(&c, c.root);
  rq32(&c, 0x800);
  rq32(&c, em);
  rq_send(&c);
  xc_sync(&c);
  xc_drop_events(&c);
  p = start("peer", "", &in, &out);
  CHECK("share.window", line_is(out, "window found"));
  CHECK("share.ids", line_is(out, "own ids"));
  CHECK("share.image", line_is(out, "image right"));
  unsigned char ev[32];
  uint32_t theirs = 0;
  int got = xc_event(&c, 28, ev, 10000);   /* PropertyNotify on my window */
  theirs = got ? prop32(&c, w, at) : 0;
  CHECK("share.property_event", got && theirs && theirs != pm);
  CHECK("share.their_window", xc_event(&c, 19, ev, 10000) && x32(&c, ev + 8) == theirs);
  say(in, "die");
  waitpid(p, &st, 0);
  CHECK("share.their_end", xc_event(&c, 17, ev, 10000) && x32(&c, ev + 8) == theirs);
  fclose(in);
  fclose(out);
  xc c2;
  CHECK("share.own_second", xc_open(&c2, 0) == 0 && prop32(&c2, c2.root, at) == w);
  if (argc > 1) {
    char l[200] = "";
    p = start("frames", argv[1], &in, &out);
    if (fgets(l, sizeof l, out))
      fputs(l, stdout);
    waitpid(p, &st, 0);
  }
  printf("share: %d passed, %d failed\n", npass, nfail);
  return nfail != 0;
}
