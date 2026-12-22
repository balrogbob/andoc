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
  __bx_clip_prop_set(w, name);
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
  __bx_wm_property(w, name);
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

void __bx_prop_delete(bx_window *w, uint32_t name) {
  for (bx_prop **pp = &w->props; *pp; pp = &(*pp)->next)
    if ((*pp)->name == name) {
      bx_prop *p = *pp;
      *pp = p->next;
      free(p->data);
      free(p);
      prop_notify(w, name, 1);
      __bx_clip_prop_deleted(w, name);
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
  __bx_prop_delete(w, name);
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
    __bx_prop_delete(w, name);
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
    bx_wr32(r->c, p + 8, s && s->window ? s->window : __bx_clip_has_windows(atom) ? BX_CLIP_WINDOW : 0);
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

/* a selection BX's own window holds (it converts to nothing) */
void __bx_selection_own(uint32_t atom, uint32_t win) {
  sel *s = sel_find(atom, 1);
  if (s) {
    s->client = NULL;
    s->window = win;
    s->time = __bx_time();
  }
}

void __bx_selection_window_gone(bx_window *w) {
  for (sel *s = sels; s; s = s->next)
    if (s->window == w->d.r.id) {
      s->window = 0;
      s->client = NULL;
      __bx_clip_owner_gone(s->atom);
    }
}

void __bx_selection_client_gone(bx_client *c) {
  for (sel *s = sels; s; s = s->next)
    if (s->client == c) {
      s->window = 0;
      s->client = NULL;
      __bx_clip_owner_gone(s->atom);
    }
}

/* ---- colours ---- */

/* The names of the X11 colour list (rgb.txt), without the greys by number,
 * which are computed, and the shades 1 to 4, which follow. Both sorted. */
static const struct {
  const char *name;
  uint32_t rgb;
} colors[] = {
    {"aliceblue", 0xf0f8ff}, {"antiquewhite", 0xfaebd7}, {"aqua", 0x00ffff}, {"aquamarine", 0x7fffd4},
    {"azure", 0xf0ffff}, {"beige", 0xf5f5dc}, {"bisque", 0xffe4c4}, {"black", 0x000000}, {"blanchedalmond", 0xffebcd},
    {"blue", 0x0000ff}, {"blueviolet", 0x8a2be2}, {"brown", 0xa52a2a}, {"burlywood", 0xdeb887},
    {"cadetblue", 0x5f9ea0}, {"chartreuse", 0x7fff00}, {"chocolate", 0xd2691e}, {"coral", 0xff7f50},
    {"cornflowerblue", 0x6495ed}, {"cornsilk", 0xfff8dc}, {"crimson", 0xdc143c}, {"cyan", 0x00ffff},
    {"darkblue", 0x00008b}, {"darkcyan", 0x008b8b}, {"darkgoldenrod", 0xb8860b}, {"darkgray", 0xa9a9a9},
    {"darkgreen", 0x006400}, {"darkgrey", 0xa9a9a9}, {"darkkhaki", 0xbdb76b}, {"darkmagenta", 0x8b008b},
    {"darkolivegreen", 0x556b2f}, {"darkorange", 0xff8c00}, {"darkorchid", 0x9932cc}, {"darkred", 0x8b0000},
    {"darksalmon", 0xe9967a}, {"darkseagreen", 0x8fbc8f}, {"darkslateblue", 0x483d8b}, {"darkslategray", 0x2f4f4f},
    {"darkslategrey", 0x2f4f4f}, {"darkturquoise", 0x00ced1}, {"darkviolet", 0x9400d3}, {"deeppink", 0xff1493},
    {"deepskyblue", 0x00bfff}, {"dimgray", 0x696969}, {"dimgrey", 0x696969}, {"dodgerblue", 0x1e90ff},
    {"firebrick", 0xb22222}, {"floralwhite", 0xfffaf0}, {"forestgreen", 0x228b22}, {"fuchsia", 0xff00ff},
    {"gainsboro", 0xdcdcdc}, {"ghostwhite", 0xf8f8ff}, {"gold", 0xffd700}, {"goldenrod", 0xdaa520},
    {"gray", 0xbebebe}, {"green", 0x00ff00}, {"greenyellow", 0xadff2f}, {"grey", 0xbebebe}, {"honeydew", 0xf0fff0},
    {"hotpink", 0xff69b4}, {"indianred", 0xcd5c5c}, {"indigo", 0x4b0082}, {"ivory", 0xfffff0}, {"khaki", 0xf0e68c},
    {"lavender", 0xe6e6fa}, {"lavenderblush", 0xfff0f5}, {"lawngreen", 0x7cfc00}, {"lemonchiffon", 0xfffacd},
    {"lightblue", 0xadd8e6}, {"lightcoral", 0xf08080}, {"lightcyan", 0xe0ffff}, {"lightgoldenrod", 0xeedd82},
    {"lightgoldenrodyellow", 0xfafad2}, {"lightgray", 0xd3d3d3}, {"lightgreen", 0x90ee90}, {"lightgrey", 0xd3d3d3},
    {"lightpink", 0xffb6c1}, {"lightsalmon", 0xffa07a}, {"lightseagreen", 0x20b2aa}, {"lightskyblue", 0x87cefa},
    {"lightslateblue", 0x8470ff}, {"lightslategray", 0x778899}, {"lightslategrey", 0x778899},
    {"lightsteelblue", 0xb0c4de}, {"lightyellow", 0xffffe0}, {"lime", 0x00ff00}, {"limegreen", 0x32cd32},
    {"linen", 0xfaf0e6}, {"magenta", 0xff00ff}, {"maroon", 0xb03060}, {"mediumaquamarine", 0x66cdaa},
    {"mediumblue", 0x0000cd}, {"mediumorchid", 0xba55d3}, {"mediumpurple", 0x9370db}, {"mediumseagreen", 0x3cb371},
    {"mediumslateblue", 0x7b68ee}, {"mediumspringgreen", 0x00fa9a}, {"mediumturquoise", 0x48d1cc},
    {"mediumvioletred", 0xc71585}, {"midnightblue", 0x191970}, {"mintcream", 0xf5fffa}, {"mistyrose", 0xffe4e1},
    {"moccasin", 0xffe4b5}, {"navajowhite", 0xffdead}, {"navy", 0x000080}, {"navyblue", 0x000080},
    {"oldlace", 0xfdf5e6}, {"olive", 0x808000}, {"olivedrab", 0x6b8e23}, {"orange", 0xffa500},
    {"orangered", 0xff4500}, {"orchid", 0xda70d6}, {"palegoldenrod", 0xeee8aa}, {"palegreen", 0x98fb98},
    {"paleturquoise", 0xafeeee}, {"palevioletred", 0xdb7093}, {"papayawhip", 0xffefd5}, {"peachpuff", 0xffdab9},
    {"peru", 0xcd853f}, {"pink", 0xffc0cb}, {"plum", 0xdda0dd}, {"powderblue", 0xb0e0e6}, {"purple", 0xa020f0},
    {"rebeccapurple", 0x663399}, {"red", 0xff0000}, {"rosybrown", 0xbc8f8f}, {"royalblue", 0x4169e1},
    {"saddlebrown", 0x8b4513}, {"salmon", 0xfa8072}, {"sandybrown", 0xf4a460}, {"seagreen", 0x2e8b57},
    {"seashell", 0xfff5ee}, {"sienna", 0xa0522d}, {"silver", 0xc0c0c0}, {"skyblue", 0x87ceeb},
    {"slateblue", 0x6a5acd}, {"slategray", 0x708090}, {"slategrey", 0x708090}, {"snow", 0xfffafa},
    {"springgreen", 0x00ff7f}, {"steelblue", 0x4682b4}, {"tan", 0xd2b48c}, {"teal", 0x008080}, {"thistle", 0xd8bfd8},
    {"tomato", 0xff6347}, {"turquoise", 0x40e0d0}, {"violet", 0xee82ee}, {"violetred", 0xd02090},
    {"webgray", 0x808080}, {"webgreen", 0x008000}, {"webgrey", 0x808080}, {"webmaroon", 0x800000},
    {"webpurple", 0x800080}, {"wheat", 0xf5deb3}, {"white", 0xffffff}, {"whitesmoke", 0xf5f5f5},
    {"x11gray", 0xbebebe}, {"x11green", 0x00ff00}, {"x11grey", 0xbebebe}, {"x11maroon", 0xb03060},
    {"x11purple", 0xa020f0}, {"yellow", 0xffff00}, {"yellowgreen", 0x9acd32},
};

static const struct {
  const char *name;
  uint32_t rgb[4];
} shades[] = {
    {"antiquewhite", {0xffefdb, 0xeedfcc, 0xcdc0b0, 0x8b8378}},
    {"aquamarine", {0x7fffd4, 0x76eec6, 0x66cdaa, 0x458b74}}, {"azure", {0xf0ffff, 0xe0eeee, 0xc1cdcd, 0x838b8b}},
    {"bisque", {0xffe4c4, 0xeed5b7, 0xcdb79e, 0x8b7d6b}}, {"blue", {0x0000ff, 0x0000ee, 0x0000cd, 0x00008b}},
    {"brown", {0xff4040, 0xee3b3b, 0xcd3333, 0x8b2323}}, {"burlywood", {0xffd39b, 0xeec591, 0xcdaa7d, 0x8b7355}},
    {"cadetblue", {0x98f5ff, 0x8ee5ee, 0x7ac5cd, 0x53868b}}, {"chartreuse", {0x7fff00, 0x76ee00, 0x66cd00, 0x458b00}},
    {"chocolate", {0xff7f24, 0xee7621, 0xcd661d, 0x8b4513}}, {"coral", {0xff7256, 0xee6a50, 0xcd5b45, 0x8b3e2f}},
    {"cornsilk", {0xfff8dc, 0xeee8cd, 0xcdc8b1, 0x8b8878}}, {"cyan", {0x00ffff, 0x00eeee, 0x00cdcd, 0x008b8b}},
    {"darkgoldenrod", {0xffb90f, 0xeead0e, 0xcd950c, 0x8b6508}},
    {"darkolivegreen", {0xcaff70, 0xbcee68, 0xa2cd5a, 0x6e8b3d}},
    {"darkorange", {0xff7f00, 0xee7600, 0xcd6600, 0x8b4500}},
    {"darkorchid", {0xbf3eff, 0xb23aee, 0x9a32cd, 0x68228b}},
    {"darkseagreen", {0xc1ffc1, 0xb4eeb4, 0x9bcd9b, 0x698b69}},
    {"darkslategray", {0x97ffff, 0x8deeee, 0x79cdcd, 0x528b8b}},
    {"deeppink", {0xff1493, 0xee1289, 0xcd1076, 0x8b0a50}}, {"deepskyblue", {0x00bfff, 0x00b2ee, 0x009acd, 0x00688b}},
    {"dodgerblue", {0x1e90ff, 0x1c86ee, 0x1874cd, 0x104e8b}}, {"firebrick", {0xff3030, 0xee2c2c, 0xcd2626, 0x8b1a1a}},
    {"gold", {0xffd700, 0xeec900, 0xcdad00, 0x8b7500}}, {"goldenrod", {0xffc125, 0xeeb422, 0xcd9b1d, 0x8b6914}},
    {"green", {0x00ff00, 0x00ee00, 0x00cd00, 0x008b00}}, {"honeydew", {0xf0fff0, 0xe0eee0, 0xc1cdc1, 0x838b83}},
    {"hotpink", {0xff6eb4, 0xee6aa7, 0xcd6090, 0x8b3a62}}, {"indianred", {0xff6a6a, 0xee6363, 0xcd5555, 0x8b3a3a}},
    {"ivory", {0xfffff0, 0xeeeee0, 0xcdcdc1, 0x8b8b83}}, {"khaki", {0xfff68f, 0xeee685, 0xcdc673, 0x8b864e}},
    {"lavenderblush", {0xfff0f5, 0xeee0e5, 0xcdc1c5, 0x8b8386}},
    {"lemonchiffon", {0xfffacd, 0xeee9bf, 0xcdc9a5, 0x8b8970}},
    {"lightblue", {0xbfefff, 0xb2dfee, 0x9ac0cd, 0x68838b}}, {"lightcyan", {0xe0ffff, 0xd1eeee, 0xb4cdcd, 0x7a8b8b}},
    {"lightgoldenrod", {0xffec8b, 0xeedc82, 0xcdbe70, 0x8b814c}},
    {"lightpink", {0xffaeb9, 0xeea2ad, 0xcd8c95, 0x8b5f65}},
    {"lightsalmon", {0xffa07a, 0xee9572, 0xcd8162, 0x8b5742}},
    {"lightskyblue", {0xb0e2ff, 0xa4d3ee, 0x8db6cd, 0x607b8b}},
    {"lightsteelblue", {0xcae1ff, 0xbcd2ee, 0xa2b5cd, 0x6e7b8b}},
    {"lightyellow", {0xffffe0, 0xeeeed1, 0xcdcdb4, 0x8b8b7a}}, {"magenta", {0xff00ff, 0xee00ee, 0xcd00cd, 0x8b008b}},
    {"maroon", {0xff34b3, 0xee30a7, 0xcd2990, 0x8b1c62}}, {"mediumorchid", {0xe066ff, 0xd15fee, 0xb452cd, 0x7a378b}},
    {"mediumpurple", {0xab82ff, 0x9f79ee, 0x8968cd, 0x5d478b}},
    {"mistyrose", {0xffe4e1, 0xeed5d2, 0xcdb7b5, 0x8b7d7b}},
    {"navajowhite", {0xffdead, 0xeecfa1, 0xcdb38b, 0x8b795e}},
    {"olivedrab", {0xc0ff3e, 0xb3ee3a, 0x9acd32, 0x698b22}}, {"orange", {0xffa500, 0xee9a00, 0xcd8500, 0x8b5a00}},
    {"orangered", {0xff4500, 0xee4000, 0xcd3700, 0x8b2500}}, {"orchid", {0xff83fa, 0xee7ae9, 0xcd69c9, 0x8b4789}},
    {"palegreen", {0x9aff9a, 0x90ee90, 0x7ccd7c, 0x548b54}},
    {"paleturquoise", {0xbbffff, 0xaeeeee, 0x96cdcd, 0x668b8b}},
    {"palevioletred", {0xff82ab, 0xee799f, 0xcd6889, 0x8b475d}},
    {"peachpuff", {0xffdab9, 0xeecbad, 0xcdaf95, 0x8b7765}}, {"pink", {0xffb5c5, 0xeea9b8, 0xcd919e, 0x8b636c}},
    {"plum", {0xffbbff, 0xeeaeee, 0xcd96cd, 0x8b668b}}, {"purple", {0x9b30ff, 0x912cee, 0x7d26cd, 0x551a8b}},
    {"red", {0xff0000, 0xee0000, 0xcd0000, 0x8b0000}}, {"rosybrown", {0xffc1c1, 0xeeb4b4, 0xcd9b9b, 0x8b6969}},
    {"royalblue", {0x4876ff, 0x436eee, 0x3a5fcd, 0x27408b}}, {"salmon", {0xff8c69, 0xee8262, 0xcd7054, 0x8b4c39}},
    {"seagreen", {0x54ff9f, 0x4eee94, 0x43cd80, 0x2e8b57}}, {"seashell", {0xfff5ee, 0xeee5de, 0xcdc5bf, 0x8b8682}},
    {"sienna", {0xff8247, 0xee7942, 0xcd6839, 0x8b4726}}, {"skyblue", {0x87ceff, 0x7ec0ee, 0x6ca6cd, 0x4a708b}},
    {"slateblue", {0x836fff, 0x7a67ee, 0x6959cd, 0x473c8b}}, {"slategray", {0xc6e2ff, 0xb9d3ee, 0x9fb6cd, 0x6c7b8b}},
    {"snow", {0xfffafa, 0xeee9e9, 0xcdc9c9, 0x8b8989}}, {"springgreen", {0x00ff7f, 0x00ee76, 0x00cd66, 0x008b45}},
    {"steelblue", {0x63b8ff, 0x5cacee, 0x4f94cd, 0x36648b}}, {"tan", {0xffa54f, 0xee9a49, 0xcd853f, 0x8b5a2b}},
    {"thistle", {0xffe1ff, 0xeed2ee, 0xcdb5cd, 0x8b7b8b}}, {"tomato", {0xff6347, 0xee5c42, 0xcd4f39, 0x8b3626}},
    {"turquoise", {0x00f5ff, 0x00e5ee, 0x00c5cd, 0x00868b}}, {"violetred", {0xff3e96, 0xee3a8c, 0xcd3278, 0x8b2252}},
    {"wheat", {0xffe7ba, 0xeed8ae, 0xcdba96, 0x8b7e66}}, {"yellow", {0xffff00, 0xeeee00, 0xcdcd00, 0x8b8b00}},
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

int __bx_named_color(const char *name, int len, uint16_t rgb[3]) {
  char n[64];
  int k = norm_name(name, len, n, sizeof n);
  if (k <= 0)
    return 0;
  /* "#rrggbb" forms are parsed by the client library, not the server */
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
  int shade = n[k - 1] >= '1' && n[k - 1] <= '4' ? n[--k] - '0' : 0;
  n[k] = 0;
  int lo = 0, hi = (int)(shade ? sizeof shades / sizeof shades[0] : sizeof colors / sizeof colors[0]) - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    int c = strcmp(n, shade ? shades[mid].name : colors[mid].name);
    if (!c) {
      uint32_t v = shade ? shades[mid].rgb[shade - 1] : colors[mid].rgb;
      for (int i = 0; i < 3; i++)
        rgb[i] = (uint16_t)((v >> (16 - 8 * i) & 255) * 257);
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

/* a cursor from the glyphs of a text font: source and mask bitmaps aligned at
 * their origins, which are the hotspot */
static int text_glyph_cursor(bx_req *r, uint32_t cid, bx_font *f, bx_font *m, int sc, int mc, uint32_t *bad) {
  if (f->is_cursor_font || (m && m->is_cursor_font))
    return cursor_add(r, cid, -1, __bx_glyph_cursor(68), 0);   /* mixed: the arrow */
  const bx_glyph *s = __bx_face_glyph(f->face, (unsigned)sc), *k = m ? __bx_face_glyph(m->face, (unsigned)mc) : NULL;
  if (!s || (m && !k)) {
    *bad = (uint32_t)(s ? mc : sc);
    return BX_BadValue;
  }
  const bx_glyph *e = k ? k : s;   /* the mask decides the size */
  int w = e->rsb - e->lsb, h = e->ascent + e->descent;
  if (w < 1 || h < 1)
    w = h = 1;
  bx_pixmap ps, pm;
  memset(&ps, 0, sizeof ps);
  ps.d.depth = 1;
  ps.d.width = w;
  ps.d.height = h;
  pm = ps;
  ps.px = calloc((size_t)w * h, 4);
  pm.px = calloc((size_t)w * h, 4);
  if (!ps.px || !pm.px) {
    free(ps.px);
    free(pm.px);
    return BX_BadAlloc;
  }
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      int gx = x + e->lsb, gy = e->ascent - y;   /* glyph coordinates, y up */
      ps.px[(size_t)y * w + x] = (uint32_t)__bx_glyph_bit(s, gx - s->lsb, s->ascent - gy);
      pm.px[(size_t)y * w + x] = k ? (uint32_t)__bx_glyph_bit(k, x, y) : 1u;
    }
  uint16_t fg[3] = {R16(r, 20), R16(r, 22), R16(r, 24)}, bg[3] = {R16(r, 26), R16(r, 28), R16(r, 30)};
  int hx = -e->lsb, hy = e->ascent;
  hx = hx < 0 ? 0 : hx >= w ? w - 1 : hx;
  hy = hy < 0 ? 0 : hy >= h ? h - 1 : hy;
  HCURSOR hc = __bx_pixmap_cursor(&ps, &pm, fg, bg, hx, hy);
  free(ps.px);
  free(pm.px);
  return cursor_add(r, cid, -1, hc, hc != NULL);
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
  bx_font *m = mf ? __bx_lookup(mf, BX_RES_FONT) : NULL;
  if (mf && !m) {
    *bad = mf;
    return BX_BadFont;
  }
  if (!f->is_cursor_font || (m && !m->is_cursor_font))
    return text_glyph_cursor(r, cid, f, m, sc, mc, bad);
  if (sc >= BX_CURSOR_GLYPHS) {
    *bad = (uint32_t)sc;
    return BX_BadValue;
  }
  if (mf && mc >= BX_CURSOR_GLYPHS) {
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
