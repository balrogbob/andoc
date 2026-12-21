/* bx_atom.c - BX: atoms, properties, selections, colormaps and colours, the
 * cursor font and cursors, and the extensions (BIG-REQUESTS, XC-MISC,
 * Generic Event). */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

/* ---- atoms ---- */

static const char *const predefined[] = {
  NULL, "PRIMARY", "SECONDARY", "ARC", "ATOM", "BITMAP", "CARDINAL", "COLORMAP", "CURSOR",
  "CUT_BUFFER0", "CUT_BUFFER1", "CUT_BUFFER2", "CUT_BUFFER3", "CUT_BUFFER4", "CUT_BUFFER5",
  "CUT_BUFFER6", "CUT_BUFFER7", "DRAWABLE", "FONT", "INTEGER", "PIXMAP", "POINT", "RECTANGLE",
  "RESOURCE_MANAGER", "RGB_COLOR_MAP", "RGB_BEST_MAP", "RGB_BLUE_MAP", "RGB_DEFAULT_MAP",
  "RGB_GRAY_MAP", "RGB_GREEN_MAP", "RGB_RED_MAP", "STRING", "VISUALID", "WINDOW", "WM_COMMAND",
  "WM_HINTS", "WM_CLIENT_MACHINE", "WM_ICON_NAME", "WM_ICON_SIZE", "WM_NAME", "WM_NORMAL_HINTS",
  "WM_SIZE_HINTS", "WM_ZOOM_HINTS", "MIN_SPACE", "NORM_SPACE", "MAX_SPACE", "END_SPACE",
  "SUPERSCRIPT_X", "SUPERSCRIPT_Y", "SUBSCRIPT_X", "SUBSCRIPT_Y", "UNDERLINE_POSITION",
  "UNDERLINE_THICKNESS", "STRIKEOUT_ASCENT", "STRIKEOUT_DESCENT", "ITALIC_ANGLE", "X_HEIGHT",
  "QUAD_WIDTH", "WEIGHT", "POINT_SIZE", "RESOLUTION", "COPYRIGHT", "NOTICE", "FONT_NAME",
  "FAMILY_NAME", "FULL_NAME", "CAP_HEIGHT", "WM_CLASS", "WM_TRANSIENT_FOR",
};

typedef struct {
  char *name;
  int len;
} atom_ent;

static atom_ent *atoms;     /* index = atom */
static uint32_t natoms;     /* last atom + 1 */
static uint32_t acap;
static uint32_t *ahash;     /* open addressing: atom numbers, 0 = empty */
static uint32_t ahcap;

static uint32_t name_hash(const char *s, int n) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < n; i++)
    h = (h ^ (unsigned char)s[i]) * 16777619u;
  return h;
}

static int ahash_grow(void) {
  uint32_t nc = ahcap ? ahcap * 2 : 1024;
  uint32_t *n = calloc(nc, sizeof *n);
  if (!n)
    return -1;
  for (uint32_t a = 1; a < natoms; a++) {
    uint32_t j = name_hash(atoms[a].name, atoms[a].len) & (nc - 1);
    while (n[j])
      j = (j + 1) & (nc - 1);
    n[j] = a;
  }
  free(ahash);
  ahash = n;
  ahcap = nc;
  return 0;
}

static uint32_t atom_find(const char *s, int n) {
  if (!ahcap)
    return 0;
  uint32_t j = name_hash(s, n) & (ahcap - 1);
  for (;;) {
    uint32_t a = ahash[j];
    if (!a)
      return 0;
    if (atoms[a].len == n && !memcmp(atoms[a].name, s, (size_t)n))
      return a;
    j = (j + 1) & (ahcap - 1);
  }
}

static uint32_t atom_add(const char *s, int n) {
  if (natoms >= 0x1fffffff)
    return 0;
  if (natoms + 1 > acap) {
    uint32_t nc = acap ? acap * 2 : 512;
    atom_ent *na = realloc(atoms, nc * sizeof *na);
    if (!na)
      return 0;
    atoms = na;
    acap = nc;
  }
  if ((natoms + 1) * 2 > ahcap && ahash_grow() < 0)
    return 0;
  char *copy = malloc((size_t)n + 1);
  if (!copy)
    return 0;
  memcpy(copy, s, (size_t)n);
  copy[n] = 0;
  uint32_t a = natoms++;
  atoms[a].name = copy;
  atoms[a].len = n;
  uint32_t j = name_hash(s, n) & (ahcap - 1);
  while (ahash[j])
    j = (j + 1) & (ahcap - 1);
  ahash[j] = a;
  return a;
}

void __bx_atoms_init(void) {
  if (natoms)
    return;
  natoms = 1;   /* atom 0 is None */
  for (size_t i = 1; i < sizeof predefined / sizeof predefined[0]; i++)
    atom_add(predefined[i], (int)strlen(predefined[i]));
}

uint32_t __bx_atom(const char *name, int len, int only_if_exists) {
  uint32_t a = atom_find(name, len);
  if (a || only_if_exists)
    return a;
  return atom_add(name, len);
}

int __bx_atom_valid(uint32_t a) { return a > 0 && a < natoms; }

const char *__bx_atom_name(uint32_t a, int *len) {
  if (!__bx_atom_valid(a))
    return NULL;
  *len = atoms[a].len;
  return atoms[a].name;
}

int __bx_InternAtom(bx_req *r, uint32_t *bad) {
  if (r->len < 8)
    return BX_BadLength;
  size_t n = R16(r, 4);
  if (r->len != ((8 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  if (R8(r, 1) > 1) {
    *bad = R8(r, 1);
    return BX_BadValue;
  }
  uint32_t a = __bx_atom((const char *)r->p + 8, (int)n, R8(r, 1));
  if (!a && !R8(r, 1))
    return BX_BadAlloc;
  unsigned char *p = __bx_reply(r->c, 0);
  if (p)
    bx_wr32(r->c, p + 8, a);
  return 0;
}

int __bx_GetAtomName(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t a = R32(r, 4);
  int n;
  const char *s = __bx_atom_name(a, &n);
  if (!s) {
    *bad = a;
    return BX_BadAtom;
  }
  unsigned char *p = __bx_reply(r->c, (size_t)n);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)n);
    memcpy(p + 32, s, (size_t)n);
  }
  return 0;
}

/* ---- properties ---- */

bx_prop *__bx_prop_find(bx_window *w, uint32_t name) {
  for (bx_prop *p = w->props; p; p = p->next)
    if (p->name == name)
      return p;
  return NULL;
}

void __bx_props_free(bx_window *w) {
  bx_prop *p = w->props;
  while (p) {
    bx_prop *n = p->next;
    free(p->data);
    free(p);
    p = n;
  }
  w->props = NULL;
}

static void prop_notify(bx_window *w, uint32_t name, int deleted) {
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_PropertyNotify;
  bx_put32le(ev + 4, w->d.r.id);
  bx_put32le(ev + 8, name);
  bx_put32le(ev + 12, __bx_time());
  ev[16] = (unsigned char)(deleted ? 1 : 0);
  __bx_deliver(w, BX_PropertyChangeMask, ev, NULL);
}

static void prop_changed(bx_window *w, uint32_t name) {
  if (!w->parent || w->parent != __bx.root || !w->host)
    return;
  static uint32_t net_wm_name, net_wm_icon, wm_protocols;
  if (!net_wm_name) {
    net_wm_name = __bx_atom("_NET_WM_NAME", 12, 0);
    net_wm_icon = __bx_atom("_NET_WM_ICON", 12, 0);
    wm_protocols = __bx_atom("WM_PROTOCOLS", 12, 0);
  }
  if (name == BX_ATOM_WM_NAME || name == net_wm_name)
    __bx_host_title(w);
  else if (name == BX_ATOM_WM_NORMAL_HINTS)
    __bx_host_hints(w);
  else if (name == net_wm_icon)
    __bx_host_icon(w);
}

/* store data (client order) into host order */
static void to_host(bx_client *c, unsigned char *d, uint32_t nbytes, int format) {
  if (!c || !c->swap)
    return;
  if (format == 16)
    for (uint32_t i = 0; i + 1 < nbytes; i += 2) {
      unsigned char t = d[i];
      d[i] = d[i + 1];
      d[i + 1] = t;
    }
  else if (format == 32)
    for (uint32_t i = 0; i + 3 < nbytes; i += 4) {
      unsigned char t = d[i];
      d[i] = d[i + 3];
      d[i + 3] = t;
      t = d[i + 1];
      d[i + 1] = d[i + 2];
      d[i + 2] = t;
    }
}

/* mode 0 Replace, 1 Prepend, 2 Append; data in client order (c may be NULL) */
static int prop_change(bx_client *c, bx_window *w, uint32_t name, uint32_t type, int format, int mode,
                       const unsigned char *data, uint32_t nbytes, int notify) {
  bx_prop *p = __bx_prop_find(w, name);
  if (p && mode != 0 && (p->type != type || p->format != format))
    return BX_BadMatch;
  unsigned char *nd;
  if (!p || mode == 0) {
    nd = malloc(nbytes ? nbytes : 1);
    if (!nd)
      return BX_BadAlloc;
    memcpy(nd, data, nbytes);
    to_host(c, nd, nbytes, format);
    if (!p) {
      p = calloc(1, sizeof *p);
      if (!p) {
        free(nd);
        return BX_BadAlloc;
      }
      p->name = name;
      p->next = w->props;   /* newest first, as ListProperties reports */
      w->props = p;
    } else {
      free(p->data);
    }
    p->data = nd;
    p->nbytes = nbytes;
    p->type = type;
    p->format = (uint8_t)format;
  } else if (nbytes) {
    if ((uint64_t)p->nbytes + nbytes > 0x7fffffff)
      return BX_BadAlloc;
    nd = malloc(p->nbytes + nbytes);
    if (!nd)
      return BX_BadAlloc;
    if (mode == 1) {
      memcpy(nd, data, nbytes);
      to_host(c, nd, nbytes, format);
      memcpy(nd + nbytes, p->data, p->nbytes);
    } else {
      memcpy(nd, p->data, p->nbytes);
      memcpy(nd + p->nbytes, data, nbytes);
      to_host(c, nd + p->nbytes, nbytes, format);
    }
    free(p->data);
    p->data = nd;
    p->nbytes += nbytes;
  }
  if (notify)
    prop_notify(w, name, 0);
  prop_changed(w, name);
  return 0;
}

int __bx_prop_set(bx_window *w, uint32_t name, uint32_t type, int format, const void *data, uint32_t nitems,
                  int notify) {
  return prop_change(NULL, w, name, type, format, 0, data, nitems * (uint32_t)(format / 8), notify);
}

int __bx_ChangeProperty(bx_req *r, uint32_t *bad) {
  if (r->len < 24)
    return BX_BadLength;
  int mode = R8(r, 1);
  uint32_t wid = R32(r, 4), name = R32(r, 8), type = R32(r, 12);
  int format = R8(r, 16);
  uint32_t n = R32(r, 20);
  if (format != 8 && format != 16 && format != 32) {
    *bad = (uint32_t)format;
    return BX_BadValue;
  }
  uint64_t nbytes = (uint64_t)n * (uint32_t)(format / 8);
  if (nbytes > r->len - 24 || r->len != ((24 + nbytes + 3) & ~(uint64_t)3))
    return BX_BadLength;
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (mode > 2) {
    *bad = (uint32_t)mode;
    return BX_BadValue;
  }
  if (!__bx_atom_valid(name)) {
    *bad = name;
    return BX_BadAtom;
  }
  if (!__bx_atom_valid(type)) {
    *bad = type;
    return BX_BadAtom;
  }
  return prop_change(r->c, w, name, type, format, mode, r->p + 24, (uint32_t)nbytes, 1);
}

static void prop_delete(bx_window *w, uint32_t name) {
  for (bx_prop **pp = &w->props; *pp; pp = &(*pp)->next)
    if ((*pp)->name == name) {
      bx_prop *p = *pp;
      *pp = p->next;
      free(p->data);
      free(p);
      prop_notify(w, name, 1);
      prop_changed(w, name);
      return;
    }
}

int __bx_DeleteProperty(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  uint32_t wid = R32(r, 4), name = R32(r, 8);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (!__bx_atom_valid(name)) {
    *bad = name;
    return BX_BadAtom;
  }
  prop_delete(w, name);
  return 0;
}

int __bx_GetProperty(bx_req *r, uint32_t *bad) {
  if (r->len != 24)
    return BX_BadLength;
  int del = R8(r, 1);
  uint32_t wid = R32(r, 4), name = R32(r, 8), type = R32(r, 12);
  uint32_t off = R32(r, 16), want = R32(r, 20);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (!__bx_atom_valid(name)) {
    *bad = name;
    return BX_BadAtom;
  }
  if (del > 1) {
    *bad = (uint32_t)del;
    return BX_BadValue;
  }
  if (type && !__bx_atom_valid(type)) {
    *bad = type;
    return BX_BadAtom;
  }
  bx_prop *p = __bx_prop_find(w, name);
  if (!p) {
    __bx_reply(r->c, 0);
    return 0;
  }
  if (type && type != p->type) {
    unsigned char *q = __bx_reply(r->c, 0);
    if (q) {
      q[1] = p->format;
      bx_wr32(r->c, q + 8, p->type);
      bx_wr32(r->c, q + 12, p->nbytes);
    }
    return 0;
  }
  uint64_t start = (uint64_t)off * 4;
  if (start > p->nbytes) {
    *bad = off;
    return BX_BadValue;
  }
  uint64_t t = p->nbytes - start;
  uint64_t l = (uint64_t)want * 4;
  if (l > t)
    l = t;
  uint32_t after = (uint32_t)(p->nbytes - (start + l));
  int unit = p->format / 8;
  /* the event comes before the reply, as in the sample server */
  int delete_now = del && after == 0;
  unsigned char *copy = malloc(l ? l : 1);
  if (!copy)
    return BX_BadAlloc;
  memcpy(copy, p->data + start, l);
  uint8_t format = p->format;
  uint32_t ptype = p->type;
  if (delete_now)
    prop_delete(w, name);
  unsigned char *q = __bx_reply(r->c, l);
  if (q) {
    q[1] = format;
    bx_wr32(r->c, q + 8, ptype);
    bx_wr32(r->c, q + 12, after);
    bx_wr32(r->c, q + 16, (uint32_t)(l / (uint64_t)unit));
    memcpy(q + 32, copy, l);
    if (r->c->swap)
      to_host(r->c, q + 32, (uint32_t)l, format);   /* host -> client is the same swap */
  }
  free(copy);
  return 0;
}

int __bx_ListProperties(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  int n = 0;
  for (bx_prop *p = w->props; p; p = p->next)
    n++;
  unsigned char *q = __bx_reply(r->c, (size_t)n * 4);
  if (q) {
    bx_wr16(r->c, q + 8, (uint32_t)n);
    int i = 0;
    for (bx_prop *p = w->props; p; p = p->next, i++)
      bx_wr32(r->c, q + 32 + 4 * i, p->name);
  }
  return 0;
}

int __bx_RotateProperties(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  int n = R16(r, 8);
  int16_t delta = (int16_t)R16(r, 10);
  if (r->len != 12 + 4 * (size_t)n)
    return BX_BadLength;
  bx_window *w = __bx_window_get(r, wid);
  if (!w) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (n == 0)
    return 0;
  uint32_t *names = malloc(sizeof(uint32_t) * (size_t)n);
  bx_prop **props = malloc(sizeof(bx_prop *) * (size_t)n);
  if (!names || !props) {
    free(names);
    free(props);
    return BX_BadAlloc;
  }
  int err = 0;
  for (int i = 0; i < n && !err; i++) {
    names[i] = R32(r, 12 + 4 * i);
    if (!__bx_atom_valid(names[i])) {
      *bad = names[i];
      err = BX_BadAtom;
      break;
    }
    for (int j = 0; j < i; j++)
      if (names[j] == names[i]) {
        *bad = names[i];
        err = BX_BadMatch;
      }
    props[i] = __bx_prop_find(w, names[i]);
    if (!err && !props[i]) {
      *bad = names[i];
      err = BX_BadMatch;
    }
  }
  if (!err && delta % n != 0) {
    /* property names[i] gets the value that names[(i + delta) mod n]... the
     * protocol: the value of property names[i] becomes the value of
     * property names[(i + delta) mod n] */
    int d = ((delta % n) + n) % n;
    struct {
      uint32_t type, nbytes;
      uint8_t format;
      unsigned char *data;
    } *v = malloc(sizeof *v * (size_t)n);
    if (!v) {
      err = BX_BadAlloc;
    } else {
      for (int i = 0; i < n; i++) {
        v[i].type = props[i]->type;
        v[i].nbytes = props[i]->nbytes;
        v[i].format = props[i]->format;
        v[i].data = props[i]->data;
      }
      for (int i = 0; i < n; i++) {
        int to = (i + d) % n;
        props[to]->type = v[i].type;
        props[to]->nbytes = v[i].nbytes;
        props[to]->format = v[i].format;
        props[to]->data = v[i].data;
      }
      free(v);
      for (int i = 0; i < n; i++) {
        prop_notify(w, names[i], 0);
        prop_changed(w, names[i]);
      }
    }
  } else if (!err) {
    for (int i = 0; i < n; i++)
      prop_notify(w, names[i], 0);
  }
  free(names);
  free(props);
  return err;
}

/* ---- selections ---- */

typedef struct sel {
  struct sel *next;
  uint32_t atom, window, time;
  bx_client *client;
} sel;
static sel *sels;

static sel *sel_find(uint32_t atom, int create) {
  for (sel *s = sels; s; s = s->next)
    if (s->atom == atom)
      return s;
  if (!create)
    return NULL;
  sel *s = calloc(1, sizeof *s);
  if (!s)
    return NULL;
  s->atom = atom;
  s->next = sels;
  sels = s;
  return s;
}

static void sel_clear_event(sel *s) {
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  ev[0] = BX_SelectionClear;
  bx_put32le(ev + 4, s->time);
  bx_put32le(ev + 8, s->window);
  bx_put32le(ev + 12, s->atom);
  __bx_event(s->client, ev);
}

/* the owner changes (client NULL = None); time already checked */
static void sel_set(sel *s, bx_client *c, uint32_t win, uint32_t time) {
  if (s->client && s->client != c && s->window)
    sel_clear_event(s);
  s->client = win ? c : NULL;
  s->window = win;
  s->time = time;
  __bx_clip_owner_changed(s->atom, s->client, s->window);
}

int __bx_SetSelectionOwner(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t wid = R32(r, 4), atom = R32(r, 8), time = R32(r, 12);
  if (wid && !__bx_window_get(r, wid)) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (!__bx_atom_valid(atom)) {
    *bad = atom;
    return BX_BadAtom;
  }
  uint32_t now = __bx_time();
  if (time == 0)
    time = now;
  sel *s = sel_find(atom, 1);
  if (!s)
    return BX_BadAlloc;
  if ((int32_t)(time - s->time) < 0 && s->time)
    return 0;
  if ((int32_t)(time - now) > 0)
    return 0;
  sel_set(s, r->c, wid, time);
  return 0;
}

int __bx_GetSelectionOwner(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t atom = R32(r, 4);
  if (!__bx_atom_valid(atom)) {
    *bad = atom;
    return BX_BadAtom;
  }
  sel *s = sel_find(atom, 0);
  unsigned char *p = __bx_reply(r->c, 0);
  if (p)
    bx_wr32(r->c, p + 8, s ? s->window : 0);
  return 0;
}

int __bx_ConvertSelection(bx_req *r, uint32_t *bad) {
  if (r->len != 24)
    return BX_BadLength;
  uint32_t req = R32(r, 4), atom = R32(r, 8), target = R32(r, 12), prop = R32(r, 16), time = R32(r, 20);
  bx_window *w = __bx_window_get(r, req);
  if (!w) {
    *bad = req;
    return BX_BadWindow;
  }
  if (!__bx_atom_valid(atom)) {
    *bad = atom;
    return BX_BadAtom;
  }
  if (!__bx_atom_valid(target)) {
    *bad = target;
    return BX_BadAtom;
  }
  if (prop && !__bx_atom_valid(prop)) {
    *bad = prop;
    return BX_BadAtom;
  }
  sel *s = sel_find(atom, 0);
  unsigned char ev[32];
  memset(ev, 0, sizeof ev);
  if (s && s->window && s->client && s->client->state == 1) {
    ev[0] = BX_SelectionRequest;
    bx_put32le(ev + 4, time);
    bx_put32le(ev + 8, s->window);
    bx_put32le(ev + 12, req);
    bx_put32le(ev + 16, atom);
    bx_put32le(ev + 20, target);
    bx_put32le(ev + 24, prop);
    __bx_event(s->client, ev);
    return 0;
  }
  if (__bx_clip_convert(r->c, atom, target, prop, req, time))
    return 0;
  ev[0] = BX_SelectionNotify;
  bx_put32le(ev + 4, time);
  bx_put32le(ev + 8, req);
  bx_put32le(ev + 12, atom);
  bx_put32le(ev + 16, target);
  bx_put32le(ev + 20, 0);
  __bx_event(r->c, ev);
  return 0;
}

/* the clipboard bridge took the selection away (a Windows program owns the
 * clipboard now) */
void __bx_selection_lost(uint32_t atom) {
  sel *s = sel_find(atom, 0);
  if (s && s->client) {
    sel_clear_event(s);
    s->client = NULL;
    s->window = 0;
    s->time = __bx_time();
  }
}

void __bx_selection_window_gone(bx_window *w) {
  for (sel *s = sels; s; s = s->next)
    if (s->window == w->d.r.id) {
      s->window = 0;
      s->client = NULL;
      __bx_clip_owner_changed(s->atom, NULL, 0);
    }
}

void __bx_selection_client_gone(bx_client *c) {
  for (sel *s = sels; s; s = s->next)
    if (s->client == c) {
      s->window = 0;
      s->client = NULL;
      __bx_clip_owner_changed(s->atom, NULL, 0);
    }
}

/* ---- colours ---- */

static const struct {
  const char *name;
  uint8_t r, g, b;
} colors[] = {
    {"aliceblue", 240, 248, 255},
    {"antiquewhite", 250, 235, 215},
    {"aqua", 0, 255, 255},
    {"aquamarine", 127, 255, 212},
    {"azure", 240, 255, 255},
    {"beige", 245, 245, 220},
    {"bisque", 255, 228, 196},
    {"black", 0, 0, 0},
    {"blanchedalmond", 255, 235, 205},
    {"blue", 0, 0, 255},
    {"blueviolet", 138, 43, 226},
    {"brown", 165, 42, 42},
    {"burlywood", 222, 184, 135},
    {"cadetblue", 95, 158, 160},
    {"chartreuse", 127, 255, 0},
    {"chocolate", 210, 105, 30},
    {"coral", 255, 127, 80},
    {"cornflowerblue", 100, 149, 237},
    {"cornsilk", 255, 248, 220},
    {"crimson", 220, 20, 60},
    {"cyan", 0, 255, 255},
    {"darkblue", 0, 0, 139},
    {"darkcyan", 0, 139, 139},
    {"darkgoldenrod", 184, 134, 11},
    {"darkgray", 169, 169, 169},
    {"darkgreen", 0, 100, 0},
    {"darkgrey", 169, 169, 169},
    {"darkkhaki", 189, 183, 107},
    {"darkmagenta", 139, 0, 139},
    {"darkolivegreen", 85, 107, 47},
    {"darkorange", 255, 140, 0},
    {"darkorchid", 153, 50, 204},
    {"darkred", 139, 0, 0},
    {"darksalmon", 233, 150, 122},
    {"darkseagreen", 143, 188, 143},
    {"darkslateblue", 72, 61, 139},
    {"darkslategray", 47, 79, 79},
    {"darkslategrey", 47, 79, 79},
    {"darkturquoise", 0, 206, 209},
    {"darkviolet", 148, 0, 211},
    {"deeppink", 255, 20, 147},
    {"deepskyblue", 0, 191, 255},
    {"dimgray", 105, 105, 105},
    {"dimgrey", 105, 105, 105},
    {"dodgerblue", 30, 144, 255},
    {"firebrick", 178, 34, 34},
    {"floralwhite", 255, 250, 240},
    {"forestgreen", 34, 139, 34},
    {"fuchsia", 255, 0, 255},
    {"gainsboro", 220, 220, 220},
    {"ghostwhite", 248, 248, 255},
    {"gold", 255, 215, 0},
    {"goldenrod", 218, 165, 32},
    {"gray", 190, 190, 190},
    {"green", 0, 255, 0},
    {"greenyellow", 173, 255, 47},
    {"grey", 190, 190, 190},
    {"honeydew", 240, 255, 240},
    {"hotpink", 255, 105, 180},
    {"indianred", 205, 92, 92},
    {"indigo", 75, 0, 130},
    {"ivory", 255, 255, 240},
    {"khaki", 240, 230, 140},
    {"lavender", 230, 230, 250},
    {"lavenderblush", 255, 240, 245},
    {"lawngreen", 124, 252, 0},
    {"lemonchiffon", 255, 250, 205},
    {"lightblue", 173, 216, 230},
    {"lightcoral", 240, 128, 128},
    {"lightcyan", 224, 255, 255},
    {"lightgoldenrodyellow", 250, 250, 210},
    {"lightgray", 211, 211, 211},
    {"lightgreen", 144, 238, 144},
    {"lightgrey", 211, 211, 211},
    {"lightpink", 255, 182, 193},
    {"lightsalmon", 255, 160, 122},
    {"lightseagreen", 32, 178, 170},
    {"lightskyblue", 135, 206, 250},
    {"lightslategray", 119, 136, 153},
    {"lightslategrey", 119, 136, 153},
    {"lightsteelblue", 176, 196, 222},
    {"lightyellow", 255, 255, 224},
    {"lime", 0, 255, 0},
    {"limegreen", 50, 205, 50},
    {"linen", 250, 240, 230},
    {"magenta", 255, 0, 255},
    {"maroon", 176, 48, 96},
    {"mediumaquamarine", 102, 205, 170},
    {"mediumblue", 0, 0, 205},
    {"mediumorchid", 186, 85, 211},
    {"mediumpurple", 147, 112, 219},
    {"mediumseagreen", 60, 179, 113},
    {"mediumslateblue", 123, 104, 238},
    {"mediumspringgreen", 0, 250, 154},
    {"mediumturquoise", 72, 209, 204},
    {"mediumvioletred", 199, 21, 133},
    {"midnightblue", 25, 25, 112},
    {"mintcream", 245, 255, 250},
    {"mistyrose", 255, 228, 225},
    {"moccasin", 255, 228, 181},
    {"navajowhite", 255, 222, 173},
    {"navy", 0, 0, 128},
    {"oldlace", 253, 245, 230},
    {"olive", 128, 128, 0},
    {"olivedrab", 107, 142, 35},
    {"orange", 255, 165, 0},
    {"orangered", 255, 69, 0},
    {"orchid", 218, 112, 214},
    {"palegoldenrod", 238, 232, 170},
    {"palegreen", 152, 251, 152},
    {"paleturquoise", 175, 238, 238},
    {"palevioletred", 219, 112, 147},
    {"papayawhip", 255, 239, 213},
    {"peachpuff", 255, 218, 185},
    {"peru", 205, 133, 63},
    {"pink", 255, 192, 203},
    {"plum", 221, 160, 221},
    {"powderblue", 176, 224, 230},
    {"purple", 160, 32, 240},
    {"rebeccapurple", 102, 51, 153},
    {"red", 255, 0, 0},
    {"rosybrown", 188, 143, 143},
    {"royalblue", 65, 105, 225},
    {"saddlebrown", 139, 69, 19},
    {"salmon", 250, 128, 114},
    {"sandybrown", 244, 164, 96},
    {"seagreen", 46, 139, 87},
    {"seashell", 255, 245, 238},
    {"sienna", 160, 82, 45},
    {"silver", 192, 192, 192},
    {"skyblue", 135, 206, 235},
    {"slateblue", 106, 90, 205},
    {"slategray", 112, 128, 144},
    {"slategrey", 112, 128, 144},
    {"snow", 255, 250, 250},
    {"springgreen", 0, 255, 127},
    {"steelblue", 70, 130, 180},
    {"tan", 210, 180, 140},
    {"teal", 0, 128, 128},
    {"thistle", 216, 191, 216},
    {"tomato", 255, 99, 71},
    {"turquoise", 64, 224, 208},
    {"violet", 238, 130, 238},
    {"wheat", 245, 222, 179},
    {"white", 255, 255, 255},
    {"whitesmoke", 245, 245, 245},
    {"yellow", 255, 255, 0},
    {"yellowgreen", 154, 205, 50},
};

/* case-insensitive, spaces ignored ("Light Gray" = "lightgray") */
static int norm_name(const char *s, int n, char *out, int cap) {
  int k = 0;
  for (int i = 0; i < n; i++) {
    char ch = s[i];
    if (ch == ' ')
      continue;
    if (ch >= 'A' && ch <= 'Z')
      ch = (char)(ch - 'A' + 'a');
    if (k + 1 >= cap)
      return -1;
    out[k++] = ch;
  }
  out[k] = 0;
  return k;
}

static int hexval(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  return -1;
}

int __bx_named_color(const char *name, int len, uint16_t rgb[3]) {
  char n[64];
  int k = norm_name(name, len, n, sizeof n);
  if (k <= 0)
    return 0;
  if (n[0] == '#') {
    /* #rgb, #rrggbb, #rrrgggbbb, #rrrrggggbbbb */
    int digits = k - 1;
    if (digits % 3 || digits < 3 || digits > 12)
      return 0;
    int per = digits / 3;
    for (int c = 0; c < 3; c++) {
      uint32_t v = 0;
      for (int i = 0; i < per; i++) {
        int h = hexval(n[1 + c * per + i]);
        if (h < 0)
          return 0;
        v = v << 4 | (uint32_t)h;
      }
      rgb[c] = (uint16_t)(v << (16 - 4 * per));
    }
    return 1;
  }
  if (!strncmp(n, "gray", 4) || !strncmp(n, "grey", 4)) {
    const char *d = n + 4;
    if (*d >= '0' && *d <= '9') {
      int v = 0;
      for (; *d >= '0' && *d <= '9' && v <= 100; d++)
        v = v * 10 + (*d - '0');
      if (*d || v > 100)
        return 0;
      int x = (v * 510 + 100) / 200;   /* round half up, as the X colour database */
      if (v == 50 || v == 90)
        x--;   /* the database's own rounding of these two */
      rgb[0] = rgb[1] = rgb[2] = (uint16_t)(x * 257);
      return 1;
    }
  }
  int lo = 0, hi = (int)(sizeof colors / sizeof colors[0]) - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    int c = strcmp(n, colors[mid].name);
    if (!c) {
      rgb[0] = (uint16_t)(colors[mid].r * 257);
      rgb[1] = (uint16_t)(colors[mid].g * 257);
      rgb[2] = (uint16_t)(colors[mid].b * 257);
      return 1;
    }
    if (c < 0)
      hi = mid - 1;
    else
      lo = mid + 1;
  }
  return 0;
}

static bx_colormap *cmap_get(uint32_t id) { return __bx_lookup(id, BX_RES_COLORMAP); }

static int cmap_ok(uint32_t id) { return id == __bx.default_cmap || cmap_get(id); }

/* the visual's 8-bit precision */
static void visual_rgb(const uint16_t in[3], uint16_t out[3], uint32_t *pixel) {
  uint32_t r = in[0] >> 8, g = in[1] >> 8, b = in[2] >> 8;
  out[0] = (uint16_t)(r * 257);
  out[1] = (uint16_t)(g * 257);
  out[2] = (uint16_t)(b * 257);
  *pixel = r << 16 | g << 8 | b;
}

int __bx_CreateColormap(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  int alloc = R8(r, 1);
  uint32_t mid = R32(r, 4), wid = R32(r, 8), vis = R32(r, 12);
  if (!__bx_id_ok(r->c, mid)) {
    *bad = mid;
    return BX_BadIDChoice;
  }
  if (!__bx_window_get(r, wid)) {
    *bad = wid;
    return BX_BadWindow;
  }
  if (vis != __bx.root_visual && vis != __bx.argb_visual) {
    *bad = vis;
    return BX_BadMatch;
  }
  if (alloc > 1) {
    *bad = (uint32_t)alloc;
    return BX_BadValue;
  }
  if (alloc == 1)
    return BX_BadMatch;   /* TrueColor has no writable cells */
  bx_colormap *m = calloc(1, sizeof *m);
  if (!m)
    return BX_BadAlloc;
  m->r.id = mid;
  m->r.type = BX_RES_COLORMAP;
  m->r.owner = r->c;
  m->visual = vis;
  m->window = wid;
  if (__bx_add(&m->r) < 0) {
    free(m);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_FreeColormap(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (id == __bx.default_cmap)
    return 0;
  bx_colormap *m = cmap_get(id);
  if (!m) {
    *bad = id;
    return BX_BadColor;
  }
  __bx_remove(id);
  free(m);
  return 0;
}

int __bx_CopyColormapAndFree(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  uint32_t mid = R32(r, 4), src = R32(r, 8);
  if (!__bx_id_ok(r->c, mid)) {
    *bad = mid;
    return BX_BadIDChoice;
  }
  if (!cmap_ok(src)) {
    *bad = src;
    return BX_BadColor;
  }
  bx_colormap *m = calloc(1, sizeof *m);
  if (!m)
    return BX_BadAlloc;
  bx_colormap *s = cmap_get(src);
  m->r.id = mid;
  m->r.type = BX_RES_COLORMAP;
  m->r.owner = r->c;
  m->visual = s ? s->visual : __bx.root_visual;
  if (__bx_add(&m->r) < 0) {
    free(m);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_InstallColormap(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  return 0;
}

int __bx_UninstallColormap(bx_req *r, uint32_t *bad) { return __bx_InstallColormap(r, bad); }

int __bx_ListInstalledColormaps(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t wid = R32(r, 4);
  if (!__bx_window_get(r, wid)) {
    *bad = wid;
    return BX_BadWindow;
  }
  unsigned char *p = __bx_reply(r->c, 4);
  if (p) {
    bx_wr16(r->c, p + 8, 1);
    bx_wr32(r->c, p + 32, __bx.default_cmap);
  }
  return 0;
}

int __bx_AllocColor(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  uint16_t in[3] = {R16(r, 8), R16(r, 10), R16(r, 12)}, out[3];
  uint32_t pixel;
  visual_rgb(in, out, &pixel);
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    bx_wr16(r->c, p + 8, out[0]);
    bx_wr16(r->c, p + 10, out[1]);
    bx_wr16(r->c, p + 12, out[2]);
    bx_wr32(r->c, p + 16, pixel);
  }
  return 0;
}

int __bx_AllocNamedColor(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  size_t n = R16(r, 8);
  if (r->len != ((12 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  uint16_t ex[3], vis[3];
  uint32_t pixel;
  if (!__bx_named_color((const char *)r->p + 12, (int)n, ex))
    return BX_BadName;
  visual_rgb(ex, vis, &pixel);
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    bx_wr32(r->c, p + 8, pixel);
    for (int i = 0; i < 3; i++) {
      bx_wr16(r->c, p + 12 + 2 * i, ex[i]);
      bx_wr16(r->c, p + 18 + 2 * i, vis[i]);
    }
  }
  return 0;
}

int __bx_LookupColor(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  size_t n = R16(r, 8);
  if (r->len != ((12 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  uint16_t ex[3], vis[3];
  uint32_t pixel;
  if (!__bx_named_color((const char *)r->p + 12, (int)n, ex))
    return BX_BadName;
  visual_rgb(ex, vis, &pixel);
  unsigned char *p = __bx_reply(r->c, 0);
  if (p)
    for (int i = 0; i < 3; i++) {
      bx_wr16(r->c, p + 8 + 2 * i, ex[i]);
      bx_wr16(r->c, p + 14 + 2 * i, vis[i]);
    }
  return 0;
}

int __bx_AllocColorCells(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  if (R16(r, 8) == 0) {
    *bad = 0;
    return BX_BadValue;
  }
  return BX_BadAlloc;
}

int __bx_AllocColorPlanes(bx_req *r, uint32_t *bad) {
  if (r->len != 16)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  if (R16(r, 8) == 0) {
    *bad = 0;
    return BX_BadValue;
  }
  return BX_BadAlloc;
}

int __bx_FreeColors(bx_req *r, uint32_t *bad) {
  if (r->len < 12 || (r->len & 3))
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  return 0;   /* read-only TrueColor cells: nothing to free */
}

int __bx_StoreColors(bx_req *r, uint32_t *bad) {
  if (r->len < 8 || (r->len - 8) % 12)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  if (r->len == 8)
    return 0;
  *bad = R32(r, 8);
  return BX_BadAccess;
}

int __bx_StoreNamedColor(bx_req *r, uint32_t *bad) {
  if (r->len < 16)
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  size_t n = R16(r, 12);
  if (r->len != ((16 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  uint16_t ex[3];
  if (!__bx_named_color((const char *)r->p + 16, (int)n, ex))
    return BX_BadName;
  *bad = R32(r, 8);
  return BX_BadAccess;
}

int __bx_QueryColors(bx_req *r, uint32_t *bad) {
  if (r->len < 8 || (r->len & 3))
    return BX_BadLength;
  uint32_t id = R32(r, 4);
  if (!cmap_ok(id)) {
    *bad = id;
    return BX_BadColor;
  }
  bx_colormap *m = cmap_get(id);
  uint32_t limit = m && m->visual == __bx.argb_visual ? 0xffffffffu : 0xffffffu;
  size_t n = (r->len - 8) / 4;
  for (size_t i = 0; i < n; i++) {
    uint32_t px = R32(r, 8 + 4 * i);
    if (px > limit) {
      *bad = px;
      return BX_BadValue;
    }
  }
  unsigned char *p = __bx_reply(r->c, n * 8);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)n);
    for (size_t i = 0; i < n; i++) {
      uint32_t px = R32(r, 8 + 4 * i);
      bx_wr16(r->c, p + 32 + 8 * i, ((px >> 16) & 0xff) * 257);
      bx_wr16(r->c, p + 34 + 8 * i, ((px >> 8) & 0xff) * 257);
      bx_wr16(r->c, p + 36 + 8 * i, (px & 0xff) * 257);
    }
  }
  return 0;
}

/* ---- fonts: the cursor font only (text fonts come in a later phase) ---- */

#define CURSOR_GLYPHS 154

static int pattern_match(const char *pat, int pn, const char *s, int sn) {
  /* '*' and '?' wildcards, case-insensitive */
  int pi = 0, si = 0, star = -1, mark = 0;
  while (si < sn) {
    char a = pi < pn ? pat[pi] : 0, b = s[si];
    if (a >= 'A' && a <= 'Z')
      a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z')
      b = (char)(b - 'A' + 'a');
    if (pi < pn && (a == '?' || a == b)) {
      pi++;
      si++;
    } else if (pi < pn && a == '*') {
      star = pi++;
      mark = si;
    } else if (star >= 0) {
      pi = star + 1;
      si = ++mark;
    } else {
      return 0;
    }
  }
  while (pi < pn && pat[pi] == '*')
    pi++;
  return pi == pn;
}

int __bx_OpenFont(bx_req *r, uint32_t *bad) {
  if (r->len < 12)
    return BX_BadLength;
  uint32_t fid = R32(r, 4);
  size_t n = R16(r, 8);
  if (r->len != ((12 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  if (!__bx_id_ok(r->c, fid)) {
    *bad = fid;
    return BX_BadIDChoice;
  }
  if (!pattern_match((const char *)r->p + 12, (int)n, "cursor", 6))
    return BX_BadName;
  bx_font *f = calloc(1, sizeof *f);
  if (!f)
    return BX_BadAlloc;
  f->r.id = fid;
  f->r.type = BX_RES_FONT;
  f->r.owner = r->c;
  f->is_cursor_font = 1;
  if (__bx_add(&f->r) < 0) {
    free(f);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_CloseFont(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t fid = R32(r, 4);
  bx_font *f = __bx_lookup(fid, BX_RES_FONT);
  if (!f) {
    *bad = fid;
    return BX_BadFont;
  }
  __bx_remove(fid);
  free(f);
  return 0;
}

/* font info of the cursor font (cell 16x16, as the standard cursor font) */
static void cursor_font_info(bx_client *c, unsigned char *q) {
  /* min-bounds, max-bounds: lsb, rsb, width, ascent, descent, attributes */
  static const int16_t minb[6] = {-8, 1, 3, 1, -7, 0};
  static const int16_t maxb[6] = {0, 16, 17, 16, 16, 0};
  for (int i = 0; i < 6; i++) {
    bx_wr16(c, q + 2 * i, (uint16_t)minb[i]);
    bx_wr16(c, q + 16 + 2 * i, (uint16_t)maxb[i]);
  }
  bx_wr16(c, q + 32, 0);                    /* min-char */
  bx_wr16(c, q + 34, CURSOR_GLYPHS - 1);    /* max-char */
  bx_wr16(c, q + 36, 0);                    /* default char */
  bx_wr16(c, q + 38, 0);                    /* properties */
  q[40] = 0;                                /* LeftToRight */
  q[41] = 0;
  q[42] = 0;
  q[43] = 1;                                /* all chars exist */
  bx_wr16(c, q + 44, 16);
  bx_wr16(c, q + 46, 0);
}

int __bx_QueryFont(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t fid = R32(r, 4);
  bx_font *f = __bx_lookup(fid, BX_RES_FONT);
  if (!f) {
    bx_gc *g = __bx_lookup(fid, BX_RES_GC);
    if (g)
      f = __bx_lookup(g->font, BX_RES_FONT);
  }
  if (!f) {
    *bad = fid;
    return BX_BadFont;
  }
  unsigned char *p = __bx_reply(r->c, 28);
  if (p) {
    cursor_font_info(r->c, p + 8);
    bx_wr32(r->c, p + 56, 0);   /* no per-char info */
  }
  return 0;
}

int __bx_QueryTextExtents(bx_req *r, uint32_t *bad) {
  if (r->len < 8)
    return BX_BadLength;
  uint32_t fid = R32(r, 4);
  bx_font *f = __bx_lookup(fid, BX_RES_FONT);
  if (!f) {
    bx_gc *g = __bx_lookup(fid, BX_RES_GC);
    if (g)
      f = __bx_lookup(g->font, BX_RES_FONT);
  }
  if (!f) {
    *bad = fid;
    return BX_BadFont;
  }
  size_t n = (r->len - 8) / 2;
  if (R8(r, 1) && n)
    n--;
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    bx_wr16(r->c, p + 8, 16);
    bx_wr16(r->c, p + 10, 0);
    bx_wr16(r->c, p + 12, 16);
    bx_wr16(r->c, p + 14, 0);
    bx_wr32(r->c, p + 16, (uint32_t)(17 * n));
    bx_wr32(r->c, p + 20, 0);
    bx_wr32(r->c, p + 24, (uint32_t)(17 * n));
  }
  return 0;
}

int __bx_ListFonts(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len < 8)
    return BX_BadLength;
  size_t n = R16(r, 6);
  if (r->len != ((8 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  int max = R16(r, 4);
  int m = max > 0 && pattern_match((const char *)r->p + 8, (int)n, "cursor", 6);
  unsigned char *p = __bx_reply(r->c, m ? 7 : 0);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)m);
    if (m) {
      p[32] = 6;
      memcpy(p + 33, "cursor", 6);
    }
  }
  return 0;
}

int __bx_ListFontsWithInfo(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len < 8)
    return BX_BadLength;
  size_t n = R16(r, 6);
  if (r->len != ((8 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  int max = R16(r, 4);
  if (max > 0 && pattern_match((const char *)r->p + 8, (int)n, "cursor", 6)) {
    unsigned char *p = __bx_reply(r->c, 28 + 8);
    if (p) {
      p[1] = 6;
      cursor_font_info(r->c, p + 8);
      bx_wr32(r->c, p + 56, 0);   /* replies hint */
      memcpy(p + 60, "cursor", 6);
    }
  }
  unsigned char *p = __bx_reply(r->c, 28);
  (void)p;   /* the last reply: name length 0 */
  return 0;
}

static char *font_path;
static size_t font_path_len;

int __bx_SetFontPath(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len < 8)
    return BX_BadLength;
  size_t n = R16(r, 4), off = 8;
  for (size_t i = 0; i < n; i++) {
    if (off >= r->len)
      return BX_BadLength;
    off += 1 + r->p[off];
  }
  if (r->len != ((off + 3) & ~(size_t)3))
    return BX_BadLength;
  char *c = malloc(off - 8 + 2);
  if (!c)
    return BX_BadAlloc;
  memcpy(c, r->p + 8, off - 8);
  free(font_path);
  font_path = n ? c : NULL;
  font_path_len = n ? off - 8 : 0;
  if (!n)
    free(c);
  return 0;
}

int __bx_GetFontPath(bx_req *r, uint32_t *bad) {
  (void)bad;
  static const char def[] = "\x09" "built-ins";
  const char *src = font_path ? font_path : def;
  size_t len = font_path ? font_path_len : sizeof def - 1;
  int n = 0;
  for (size_t o = 0; o < len; o += 1 + (unsigned char)src[o])
    n++;
  unsigned char *p = __bx_reply(r->c, len);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)n);
    memcpy(p + 32, src, len);
  }
  return 0;
}

/* ---- cursors ---- */

void __bx_cursor_unref(bx_cursor *cu) {
  if (!cu || --cu->refs > 0)
    return;
  if (cu->owned && cu->hc)
    DestroyCursor(cu->hc);
  free(cu);
}

static int cursor_add(bx_req *r, uint32_t cid, int shape, HCURSOR hc, int owned) {
  bx_cursor *cu = calloc(1, sizeof *cu);
  if (!cu) {
    if (owned && hc)
      DestroyCursor(hc);
    return BX_BadAlloc;
  }
  cu->r.id = cid;
  cu->r.type = BX_RES_CURSOR;
  cu->r.owner = r->c;
  cu->refs = 1;
  cu->shape = shape;
  cu->hc = hc;
  cu->owned = owned;
  if (__bx_add(&cu->r) < 0) {
    __bx_cursor_unref(cu);
    return BX_BadAlloc;
  }
  return 0;
}

int __bx_CreateGlyphCursor(bx_req *r, uint32_t *bad) {
  if (r->len != 32)
    return BX_BadLength;
  uint32_t cid = R32(r, 4), sf = R32(r, 8), mf = R32(r, 12);
  int sc = R16(r, 16), mc = R16(r, 18);
  if (!__bx_id_ok(r->c, cid)) {
    *bad = cid;
    return BX_BadIDChoice;
  }
  bx_font *f = __bx_lookup(sf, BX_RES_FONT);
  if (!f) {
    *bad = sf;
    return BX_BadFont;
  }
  if (mf && !__bx_lookup(mf, BX_RES_FONT)) {
    *bad = mf;
    return BX_BadFont;
  }
  if (sc >= CURSOR_GLYPHS) {
    *bad = (uint32_t)sc;
    return BX_BadValue;
  }
  if (mf && mc >= CURSOR_GLYPHS) {
    *bad = (uint32_t)mc;
    return BX_BadValue;
  }
  return cursor_add(r, cid, sc, __bx_glyph_cursor(sc), 0);
}

int __bx_CreateCursor(bx_req *r, uint32_t *bad) {
  if (r->len != 32)
    return BX_BadLength;
  uint32_t cid = R32(r, 4), src = R32(r, 8), msk = R32(r, 12);
  if (!__bx_id_ok(r->c, cid)) {
    *bad = cid;
    return BX_BadIDChoice;
  }
  bx_pixmap *s = __bx_lookup(src, BX_RES_PIXMAP);
  if (!s) {
    *bad = src;
    return BX_BadPixmap;
  }
  bx_pixmap *m = NULL;
  if (msk) {
    m = __bx_lookup(msk, BX_RES_PIXMAP);
    if (!m) {
      *bad = msk;
      return BX_BadPixmap;
    }
    if (m->d.depth != 1 || m->d.width != s->d.width || m->d.height != s->d.height)
      return BX_BadMatch;
  }
  if (s->d.depth != 1)
    return BX_BadMatch;
  int hx = R16(r, 28), hy = R16(r, 30);
  if (hx >= s->d.width || hy >= s->d.height)
    return BX_BadMatch;
  uint16_t fg[3] = {R16(r, 16), R16(r, 18), R16(r, 20)}, bg[3] = {R16(r, 22), R16(r, 24), R16(r, 26)};
  HCURSOR hc = __bx_pixmap_cursor(s, m, fg, bg, hx, hy);
  return cursor_add(r, cid, -1, hc, hc != NULL);
}

int __bx_FreeCursor(bx_req *r, uint32_t *bad) {
  if (r->len != 8)
    return BX_BadLength;
  uint32_t cid = R32(r, 4);
  bx_cursor *cu = __bx_lookup(cid, BX_RES_CURSOR);
  if (!cu) {
    *bad = cid;
    return BX_BadCursor;
  }
  __bx_remove(cid);
  cu->r.owner = NULL;
  __bx_cursor_unref(cu);
  return 0;
}

int __bx_RecolorCursor(bx_req *r, uint32_t *bad) {
  if (r->len != 20)
    return BX_BadLength;
  uint32_t cid = R32(r, 4);
  if (!__bx_lookup(cid, BX_RES_CURSOR)) {
    *bad = cid;
    return BX_BadCursor;
  }
  return 0;   /* system cursors keep their colours */
}

int __bx_QueryBestSize(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  int cls = R8(r, 1);
  uint32_t d = R32(r, 4);
  int w = R16(r, 8), h = R16(r, 10);
  if (cls > 2) {
    *bad = (uint32_t)cls;
    return BX_BadValue;
  }
  int err = 0;
  bx_drawable *dr = __bx_drawable_get(r, d, &err);
  if (!dr) {
    *bad = d;
    return err;
  }
  if (cls != 0 && dr->is_window && ((bx_window *)dr)->cls == 2)
    return BX_BadMatch;
  if (cls == 0) {
    w = GetSystemMetrics(SM_CXCURSOR);
    h = GetSystemMetrics(SM_CYCURSOR);
    if (w <= 0)
      w = 32;
    if (h <= 0)
      h = 32;
  }
  unsigned char *p = __bx_reply(r->c, 0);
  if (p) {
    bx_wr16(r->c, p + 8, (uint32_t)w);
    bx_wr16(r->c, p + 10, (uint32_t)h);
  }
  return 0;
}

/* ---- extensions ---- */

enum { EXT_BIGREQ = 128, EXT_XCMISC = 129, EXT_GE = 130 };
static const struct {
  const char *name;
  uint8_t major;
} exts[] = {
  {"BIG-REQUESTS", EXT_BIGREQ},
  {"XC-MISC", EXT_XCMISC},
  {"Generic Event Extension", EXT_GE},
};
#define NEXT (sizeof exts / sizeof exts[0])

int __bx_QueryExtension(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len < 8)
    return BX_BadLength;
  size_t n = R16(r, 4);
  if (r->len != ((8 + n + 3) & ~(size_t)3))
    return BX_BadLength;
  unsigned char *p = __bx_reply(r->c, 0);
  if (!p)
    return 0;
  for (size_t i = 0; i < NEXT; i++)
    if (strlen(exts[i].name) == n && !memcmp(exts[i].name, r->p + 8, n)) {
      p[8] = 1;
      p[9] = exts[i].major;
      return 0;
    }
  return 0;
}

int __bx_ListExtensions(bx_req *r, uint32_t *bad) {
  (void)bad;
  if (r->len != 4)
    return BX_BadLength;
  size_t total = 0;
  for (size_t i = 0; i < NEXT; i++)
    total += 1 + strlen(exts[i].name);
  unsigned char *p = __bx_reply(r->c, total);
  if (p) {
    p[1] = (unsigned char)NEXT;
    unsigned char *q = p + 32;
    for (size_t i = 0; i < NEXT; i++) {
      size_t l = strlen(exts[i].name);
      *q++ = (unsigned char)l;
      memcpy(q, exts[i].name, l);
      q += l;
    }
  }
  return 0;
}

int __bx_Extension(bx_req *r, uint32_t *bad) {
  bx_client *c = r->c;
  (void)bad;
  switch (r->op) {
  case EXT_BIGREQ:
    if (r->data != 0)
      return BX_BadRequest;
    if (r->len != 4)
      return BX_BadLength;
    c->big = 1;
    {
      unsigned char *p = __bx_reply(c, 0);
      if (p)
        bx_wr32(c, p + 8, 4u << 20);
    }
    return 0;
  case EXT_XCMISC:
    if (r->data == 0) {   /* GetVersion */
      if (r->len != 8)
        return BX_BadLength;
      unsigned char *p = __bx_reply(c, 0);
      if (p) {
        bx_wr16(c, p + 8, 1);
        bx_wr16(c, p + 10, 1);
      }
      return 0;
    }
    if (r->data == 1) {   /* GetXIDRange: the largest free run */
      if (r->len != 4)
        return BX_BadLength;
      uint32_t best = 0, bestn = 0, run = 0, runn = 0;
      for (uint32_t i = 1; i <= c->mask; i++) {
        uint32_t id = c->base | i;
        if (!__bx_lookup_any(id)) {
          if (!runn)
            run = id;
          runn++;
          if (runn > bestn) {
            best = run;
            bestn = runn;
          }
        } else {
          runn = 0;
        }
        if (bestn > 4096 && !runn)
          break;
      }
      unsigned char *p = __bx_reply(c, 0);
      if (p) {
        bx_wr32(c, p + 8, best);
        bx_wr32(c, p + 12, bestn);
      }
      return 0;
    }
    if (r->data == 2) {   /* GetXIDList */
      if (r->len != 8)
        return BX_BadLength;
      uint32_t want = R32(r, 4);
      if (want > 65536)
        want = 65536;
      uint32_t *ids = malloc(sizeof(uint32_t) * (want ? want : 1));
      if (!ids)
        return BX_BadAlloc;
      uint32_t n = 0;
      for (uint32_t i = 1; i <= c->mask && n < want; i++)
        if (!__bx_lookup_any(c->base | i))
          ids[n++] = c->base | i;
      unsigned char *p = __bx_reply(c, (size_t)n * 4);
      if (p) {
        bx_wr32(c, p + 8, n);
        for (uint32_t i = 0; i < n; i++)
          bx_wr32(c, p + 32 + 4 * i, ids[i]);
      }
      free(ids);
      return 0;
    }
    return BX_BadRequest;
  case EXT_GE:
    if (r->data == 0) {
      if (r->len != 8)
        return BX_BadLength;
      unsigned char *p = __bx_reply(c, 0);
      if (p) {
        bx_wr16(c, p + 8, 1);
        bx_wr16(c, p + 10, 0);
      }
      return 0;
    }
    return BX_BadRequest;
  }
  return BX_BadRequest;
}
