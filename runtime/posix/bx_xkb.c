/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_xkb.c - BX: the XKEYBOARD extension 1.0.
 *
 * One device (id 3, the core keyboard) with one group. The keymap is made
 * from the same table as the core one (the Windows layout, bx_host.c): each
 * key gets one of seven key types and up to four levels, level three being
 * AltGr. Clients can read everything and set the controls and per-client
 * flags; changes of the map, names and indicators are refused, as Windows
 * owns the keyboard. */
#include <stdlib.h>
#include <string.h>
#include <wctype.h>
#include "bx_internal.h"

#define XKB_EVENT 70
#define XKB_ERROR 136       /* BadKeyboard */
#define DEVICE 3
#define MINKC 8
#define NKEYS 248

enum { EvNewKeyboard, EvMap, EvState, EvControls, EvIndicatorState, NEV = 12 };

/* virtual modifiers and the real ones they stand for */
enum { VNum, VLevel3, VAlt, VSuper, NVMODS };
static const uint8_t vmod_real[NVMODS] = {BX_Mod2Mask, BX_Mod5Mask, BX_Mod1Mask, BX_Mod4Mask};
static const char *const vmod_name[NVMODS] = {"NumLock", "LevelThree", "Alt", "Super"};

typedef struct xkbclient {
  struct xkbclient *next;
  bx_client *c;
  uint32_t sel[NEV];         /* the details selected, per event type */
  uint32_t flags;            /* PerClientFlags */
} xkbclient;
static xkbclient *xclients;

static struct {
  uint32_t enabled;          /* boolean controls; bit 0 RepeatKeys */
  uint16_t delay, interval;
} ctl = {1, 500, 33};

int __bx_key_repeat;         /* the KeyRelease being delivered is of an autorepeat */

static xkbclient *client_of(bx_client *c, int create) {
  for (xkbclient *x = xclients; x; x = x->next)
    if (x->c == c)
      return x;
  xkbclient *x = create ? calloc(1, sizeof *x) : NULL;
  if (x) {
    x->c = c;
    x->next = xclients;
    xclients = x;
  }
  return x;
}

int __bx_xkb_skips_release(bx_client *c) {
  xkbclient *x = client_of(c, 0);
  return x && x->flags & 1;   /* DetectableAutorepeat */
}

int __bx_xkb_repeats(void) { return ctl.enabled & 1; }

/* ---- state ---- */

typedef struct state {
  uint8_t base, locked;
  uint16_t buttons;
} state;
static state last;

static state now(void) {
  uint32_t s = __bx_key_state();
  state r = {(uint8_t)(s & 0xff & ~(BX_LockMask | BX_Mod2Mask)), (uint8_t)(s & (BX_LockMask | BX_Mod2Mask)),
             (uint16_t)(s & 0x1f00)};
  if (__bx.keys_down[66 / 8] >> (66 % 8) & 1)
    r.base |= BX_LockMask;
  if (__bx.keys_down[77 / 8] >> (77 % 8) & 1)
    r.base |= BX_Mod2Mask;
  return r;
}

static uint32_t indicators(state s) { return (s.locked & BX_LockMask ? 1u : 0) | (s.locked & BX_Mod2Mask ? 2u : 0); }

static void header(unsigned char *ev, int type) {
  memset(ev, 0, 32);
  ev[0] = XKB_EVENT;
  ev[1] = (unsigned char)type;
  bx_put32le(ev + 4, __bx_time());
  ev[8] = DEVICE;
}

static void send(int type, uint32_t changed, const unsigned char *ev, bx_client *skip) {
  for (xkbclient *x = xclients; x; x = x->next)
    if (x->sel[type] & changed && x->c != skip)
      __bx_event(x->c, ev);
}

void __bx_xkb_state(int keycode, int event_type) {
  if (!xclients)
    return;
  state s = now(), o = last;
  last = s;
  uint8_t m = s.base | s.locked, om = o.base | o.locked;
  uint32_t ch = 0;
  if (m != om)
    ch |= 1 | 1u << 8 | 1u << 9 | 1u << 10 | 1u << 11 | 1u << 12;   /* effective, compat, grab and lookup state */
  if (s.base != o.base)
    ch |= 2;
  if (s.locked != o.locked)
    ch |= 8;
  if (s.buttons != o.buttons)
    ch |= 1u << 13;
  unsigned char ev[32];
  if (ch) {
    header(ev, EvState);
    ev[9] = m;
    ev[10] = s.base;
    ev[12] = s.locked;
    for (int i = 19; i < 24; i++)
      ev[i] = m;
    ev[24] = (unsigned char)s.buttons;
    ev[25] = (unsigned char)(s.buttons >> 8);
    ev[26] = (unsigned char)ch;
    ev[27] = (unsigned char)(ch >> 8);
    ev[28] = (unsigned char)keycode;
    ev[29] = (unsigned char)event_type;
    send(EvState, ch, ev, NULL);
  }
  uint32_t led = indicators(s), och = led ^ indicators(o);
  if (och) {
    header(ev, EvIndicatorState);
    bx_put32le(ev + 12, led);
    bx_put32le(ev + 16, och);
    send(EvIndicatorState, och, ev, NULL);
  }
}

/* ---- the keymap ---- */

typedef struct mapentry {
  uint8_t level, mods, vmods, preserve;   /* mods: real ones besides those of vmods; preserve: real mods */
} mapentry;
typedef struct keytype {
  const char *name;
  uint8_t mods, vmods, levels, nmap;
  mapentry map[6];
  const char *level_name[4];
} keytype;
#define S BX_ShiftMask
#define L BX_LockMask
#define N (1 << VNum)
#define L3 (1 << VLevel3)
enum { TOne, TTwo, TAlpha, TKeypad, TFour, TFourAlpha, TFourSemi, NTYPES };
static const keytype types[NTYPES] = {
  {"ONE_LEVEL", 0, 0, 1, 0, {{0}}, {"Any"}},
  {"TWO_LEVEL", S, 0, 2, 1, {{1, S, 0, 0}}, {"Base", "Shift"}},
  {"ALPHABETIC", S | L, 0, 2, 2, {{1, S, 0, 0}, {1, L, 0, 0}}, {"Base", "Caps"}},
  {"KEYPAD", S, N, 2, 2, {{1, S, 0, 0}, {1, 0, N, 0}}, {"Base", "Number"}},
  {"FOUR_LEVEL", S, L3, 4, 3, {{1, S, 0, 0}, {2, 0, L3, 0}, {3, S, L3, 0}}, {"Base", "Shift", "AltGr", "Shift AltGr"}},
  {"FOUR_LEVEL_ALPHABETIC", S | L, L3, 4, 6,
   {{1, S, 0, 0}, {1, L, 0, 0}, {2, 0, L3, 0}, {3, S, L3, 0}, {3, L, L3, 0}, {2, S | L, L3, 0}},
   {"Base", "Shift", "AltGr", "Shift AltGr"}},
  {"FOUR_LEVEL_SEMIALPHABETIC", S | L, L3, 4, 6,
   {{1, S, 0, 0}, {1, L, 0, 0}, {2, 0, L3, 0}, {3, S, L3, 0}, {2, L, L3, L}, {3, S | L, L3, L}},
   {"Base", "Shift", "AltGr", "Shift AltGr"}},
};
#undef S
#undef L
#undef N
#undef L3

static uint8_t real_mods(uint8_t mods, uint32_t vmods) {
  for (int i = 0; i < NVMODS; i++)
    if (vmods >> i & 1)
      mods |= vmod_real[i];
  return mods;
}

/* the character of a keysym, 0 if it is not one */
static uint32_t sym_char(uint32_t s) {
  if ((s >= 0x20 && s < 0x7f) || (s >= 0xa0 && s <= 0xff))
    return s;
  return s >= 0x1000100 && s <= 0x110ffff ? s & 0xffffff : 0;
}

static int case_pair(uint32_t a, uint32_t b) {
  uint32_t x = sym_char(a), y = sym_char(b);
  return x && y && x != y && towupper((wint_t)x) == (wint_t)y && towlower((wint_t)y) == (wint_t)x;
}

/* the type, number of levels and keysyms of a key; 0 levels: an unused key */
static int key_levels(int kc, int *type, uint32_t sym[4]) {
  sym[0] = __bx_keymap_keysym(kc, 0);
  sym[1] = __bx_keymap_keysym(kc, 1);
  sym[2] = __bx_keymap_keysym(kc, 4);
  sym[3] = __bx_keymap_keysym(kc, 5);
  *type = TOne;
  if (sym[2] || sym[3]) {
    *type = !case_pair(sym[0], sym[1]) ? TFour : case_pair(sym[2], sym[3]) ? TFourAlpha : TFourSemi;
    return 4;
  }
  if (sym[1] && sym[1] != sym[0]) {
    *type = case_pair(sym[0], sym[1])                                                             ? TAlpha
            : (sym[0] >= 0xff80 && sym[0] <= 0xffbd) || (sym[1] >= 0xff80 && sym[1] <= 0xffbd) ? TKeypad
                                                                                                    : TTwo;
    return 2;
  }
  return sym[0] ? 1 : 0;
}

/* the modifiers a key is bound to */
static uint8_t key_mods(int kc) {
  uint8_t map[8][4], m = 0;
  __bx_modmap_get(map);
  for (int i = 0; i < 8; i++)
    for (int k = 0; k < 4; k++)
      if (map[i][k] == kc)
        m |= (uint8_t)(1u << i);
  return m;
}

static uint32_t key_vmods(int kc) {
  uint8_t m = key_mods(kc);
  uint32_t v = 0;
  for (int i = 0; i < NVMODS; i++)
    if (m & vmod_real[i])
      v |= 1u << i;
  return v;
}

/* the action of a modifier key, 8 bytes; 0 if the key has none */
static int key_action(int kc, unsigned char a[8]) {
  uint8_t m = key_mods(kc);
  memset(a, 0, 8);
  if (!m)
    return 0;
  int lock = m & (BX_LockMask | BX_Mod2Mask);
  a[0] = lock ? 3 : 1;     /* LockMods, SetMods */
  a[1] = lock ? 0 : 1;     /* SetMods: ClearLocks */
  a[2] = a[3] = m;
  uint32_t v = key_vmods(kc);
  a[4] = (unsigned char)(v >> 8);
  a[5] = (unsigned char)v;
  if (v)
    a[3] = 0;              /* the real modifiers come from the virtual ones */
  return 1;
}

/* ---- replies of variable size ---- */

typedef struct buf {
  bx_client *c;
  unsigned char *p;
  size_t n, cap;
  int err;
} buf;

static unsigned char *room(buf *b, size_t n) {
  if (b->n + n > b->cap) {
    size_t nc = (b->cap ? b->cap * 2 : 1024) + n;
    unsigned char *np = realloc(b->p, nc);
    if (!np) {
      b->err = 1;
      static unsigned char scrap[4096];
      return scrap;
    }
    b->p = np;
    b->cap = nc;
  }
  memset(b->p + b->n, 0, n);
  b->n += n;
  return b->p + b->n - n;
}
static void p8(buf *b, uint32_t v) { *room(b, 1) = (unsigned char)v; }
static void p16(buf *b, uint32_t v) { bx_wr16(b->c, room(b, 2), v); }
static void p32(buf *b, uint32_t v) { bx_wr32(b->c, room(b, 4), v); }
static void pad4(buf *b) {
  while (b->n % 4 && !b->err)
    p8(b, 0);
}

/* sends the reply: b holds everything from byte 8 on */
static int finish(buf *b, uint8_t data) {
  pad4(b);
  while (b->n < 24 && !b->err)
    p32(b, 0);
  if (b->err) {
    free(b->p);
    return BX_BadAlloc;
  }
  unsigned char *p = __bx_reply(b->c, b->n - 24);
  if (p) {
    p[1] = data;
    memcpy(p + 8, b->p, b->n);
  }
  free(b->p);
  return 0;
}

/* ---- GetMap ---- */

enum { PTypes = 1, PSyms = 2, PModMap = 4, PExplicit = 8, PActions = 16, PBehaviors = 32, PVMods = 64, PVModMap = 128 };

static int get_map(bx_req *r, uint32_t *bad) {
  if (r->len != 28)
    return BX_BadLength;
  uint32_t full = R16(r, 6), part = R16(r, 8);
  if (full & part || (full | part) & ~0xffu) {
    *bad = full & part ? full & part : full | part;
    return BX_BadMatch;
  }
  /* first and count of types, syms, actions, behaviors, explicit, modmap, vmodmap */
  static const uint8_t at[7] = {10, 12, 14, 16, 20, 22, 24}, bit[7] = {PTypes, PSyms, PActions, PBehaviors, PExplicit, PModMap, PVModMap};
  int first[7] = {0}, n[7] = {0};
  for (int i = 0; i < 7; i++) {
    int lo = i ? MINKC : 0, cnt = i ? NKEYS : NTYPES;
    if (full & bit[i]) {
      first[i] = lo;
      n[i] = cnt;
    } else if (part & bit[i]) {
      first[i] = R8(r, at[i]);
      n[i] = R8(r, at[i] + 1);
      if (first[i] < lo || first[i] + n[i] > lo + cnt) {
        *bad = (uint32_t)first[i] << 8 | (uint32_t)n[i];
        return BX_BadValue;
      }
    }
  }
  uint32_t vm = (full & PVMods ? 0xffff : part & PVMods ? R16(r, 18) : 0) & ((1u << NVMODS) - 1);
  int nsyms = 0, nact = 0, nmod = 0, nvm = 0, type;
  uint32_t sym[4];
  unsigned char act[8];
  for (int k = 0; k < n[1]; k++)
    nsyms += key_levels(first[1] + k, &type, sym);
  for (int k = 0; k < n[2]; k++)
    if (key_action(first[2] + k, act))
      nact += key_levels(first[2] + k, &type, sym);
  for (int k = 0; k < n[5]; k++)
    nmod += key_mods(first[5] + k) != 0;
  for (int k = 0; k < n[6]; k++)
    nvm += key_vmods(first[6] + k) != 0;
  buf b = {.c = r->c};
  p16(&b, 0);
  p8(&b, MINKC);
  p8(&b, 255);
  p16(&b, full | part);
  p8(&b, (uint32_t)first[0]);
  p8(&b, (uint32_t)n[0]);
  p8(&b, NTYPES);
  p8(&b, (uint32_t)first[1]);
  p16(&b, (uint32_t)nsyms);
  p8(&b, (uint32_t)n[1]);
  p8(&b, (uint32_t)first[2]);
  p16(&b, (uint32_t)nact);
  p8(&b, (uint32_t)n[2]);
  p8(&b, (uint32_t)first[3]);
  p8(&b, (uint32_t)n[3]);
  p8(&b, 0);
  p8(&b, (uint32_t)first[4]);
  p8(&b, (uint32_t)n[4]);
  p8(&b, 0);
  p8(&b, (uint32_t)first[5]);
  p8(&b, (uint32_t)n[5]);
  p8(&b, (uint32_t)nmod);
  p8(&b, (uint32_t)first[6]);
  p8(&b, (uint32_t)n[6]);
  p8(&b, (uint32_t)nvm);
  p8(&b, 0);
  p16(&b, vm);
  for (int i = 0; i < n[0]; i++) {
    const keytype *t = &types[first[0] + i];
    int pres = 0;
    for (int k = 0; k < t->nmap; k++)
      pres |= t->map[k].preserve;
    p8(&b, real_mods(t->mods, t->vmods));
    p8(&b, t->mods);
    p16(&b, t->vmods);
    p8(&b, t->levels);
    p8(&b, t->nmap);
    p8(&b, pres != 0);
    p8(&b, 0);
    for (int k = 0; k < t->nmap; k++) {
      const mapentry *e = &t->map[k];
      p8(&b, 1);
      p8(&b, real_mods(e->mods, e->vmods));
      p8(&b, e->level);
      p8(&b, e->mods);
      p16(&b, e->vmods);
      p16(&b, 0);
    }
    for (int k = 0; k < t->nmap && pres; k++) {
      p8(&b, t->map[k].preserve);
      p8(&b, t->map[k].preserve);
      p16(&b, 0);
    }
  }
  for (int k = 0; k < n[1]; k++) {
    int w = key_levels(first[1] + k, &type, sym);
    for (int i = 0; i < 4; i++)
      p8(&b, (uint32_t)type);
    p8(&b, w != 0);    /* one group; out of range groups wrap */
    p8(&b, (uint32_t)w);
    p16(&b, (uint32_t)w);
    for (int i = 0; i < w; i++)
      p32(&b, sym[i]);
  }
  if (n[2]) {
    for (int k = 0; k < n[2]; k++)
      p8(&b, key_action(first[2] + k, act) ? (uint32_t)key_levels(first[2] + k, &type, sym) : 0);
    pad4(&b);
    for (int k = 0; k < n[2]; k++)
      if (key_action(first[2] + k, act))
        for (int i = key_levels(first[2] + k, &type, sym); i > 0; i--)
          memcpy(room(&b, 8), act, 8);
  }
  for (int i = 0; i < NVMODS; i++)
    if (vm >> i & 1)
      p8(&b, vmod_real[i]);
  pad4(&b);
  for (int k = 0; k < n[5]; k++)
    if (key_mods(first[5] + k)) {
      p8(&b, (uint32_t)(first[5] + k));
      p8(&b, key_mods(first[5] + k));
    }
  pad4(&b);
  for (int k = 0; k < n[6]; k++)
    if (key_vmods(first[6] + k)) {
      p8(&b, (uint32_t)(first[6] + k));
      p8(&b, 0);
      p16(&b, key_vmods(first[6] + k));
    }
  return finish(&b, DEVICE);
}

/* ---- names ---- */

static uint32_t atom(const char *s) { return __bx_atom(s, (int)strlen(s), 0); }

/* The four-character key names of XKB for evdev keycodes from 9 on; those not
 * listed are I and the number. */
static const char key_names[] =
    "ESC AE01AE02AE03AE04AE05AE06AE07AE08AE09AE10AE11AE12BKSPTAB AD01AD02AD03AD04AD05AD06AD07AD08AD09AD10AD11AD12RTRN"
    "LCTLAC01AC02AC03AC04AC05AC06AC07AC08AC09AC10AC11TLDELFSHBKSLAB01AB02AB03AB04AB05AB06AB07AB08AB09AB10RTSHKPMU"
    "LALTSPCECAPSFK01FK02FK03FK04FK05FK06FK07FK08FK09FK10NMLKSCLKKP7 KP8 KP9 KPSUKP4 KP5 KP6 KPADKP1 KP2 KP3 KP0 KPDL"
    "        LSGTFK11FK12AB11KATAHIRAHENKHKTGMUHEJPCMKPENRCTLKPDVPRSCRALTLNFDHOMEUP  PGUPLEFTRGHTEND DOWNPGDNINS DELE"
    "I120MUTEVOL-VOL+POWRKPEQI126PAUSI128I129HNGLHJCVAE13LWINRWINCOMP";

static void key_name(int kc, char out[4]) {
  size_t i = (size_t)(kc - 9) * 4;
  if (kc >= 9 && i + 4 <= sizeof key_names - 1 && key_names[i] != ' ') {
    for (int k = 0; k < 4; k++)
      out[k] = key_names[i + (size_t)k] == ' ' ? 0 : key_names[i + (size_t)k];
    return;
  }
  out[0] = 'I';
  out[1] = (char)('0' + kc / 100);
  out[2] = (char)('0' + kc / 10 % 10);
  out[3] = (char)('0' + kc % 10);
}

static const char *const led_name[3] = {"Caps Lock", "Num Lock", "Scroll Lock"};

static int get_names(bx_req *r) {
  if (r->len != 12)
    return BX_BadLength;
  uint32_t which = R32(r, 8) & 0x3fff;
  which &= ~(1u << 1 | 1u << 10 | 1u << 13);   /* no geometry, aliases or radio groups */
  int nlev = 0;
  for (int i = 0; i < NTYPES; i++)
    nlev += types[i].levels;
  buf b = {.c = r->c};
  p32(&b, which);
  p8(&b, MINKC);
  p8(&b, 255);
  p8(&b, which & 0xc0 ? NTYPES : 0);
  p8(&b, which >> 12 & 1);
  p16(&b, which >> 11 & 1 ? (1u << NVMODS) - 1 : 0);
  p8(&b, which >> 9 & 1 ? MINKC : 0);
  p8(&b, which >> 9 & 1 ? NKEYS : 0);
  p32(&b, which >> 8 & 1 ? 7 : 0);
  p8(&b, 0);
  p8(&b, 0);
  p16(&b, which >> 7 & 1 ? (uint32_t)nlev : 0);
  p32(&b, 0);
  static const char *const part[6] = {"evdev", NULL, "windows", "windows", "complete", "complete"};
  for (int i = 0; i < 6; i++)
    if (which >> i & 1)
      p32(&b, atom(part[i]));
  for (int i = 0; i < NTYPES && which >> 6 & 1; i++)
    p32(&b, atom(types[i].name));
  if (which >> 7 & 1) {
    for (int i = 0; i < NTYPES; i++)
      p8(&b, types[i].levels);
    pad4(&b);
    for (int i = 0; i < NTYPES; i++)
      for (int k = 0; k < types[i].levels; k++)
        p32(&b, atom(types[i].level_name[k]));
  }
  for (int i = 0; i < 3 && which >> 8 & 1; i++)
    p32(&b, atom(led_name[i]));
  for (int i = 0; i < NVMODS && which >> 11 & 1; i++)
    p32(&b, atom(vmod_name[i]));
  if (which >> 12 & 1)
    p32(&b, atom("Windows layout"));
  for (int i = 0; i < NKEYS && which >> 9 & 1; i++) {
    char nm[4];
    key_name(MINKC + i, nm);
    memcpy(room(&b, 4), nm, 4);
  }
  return finish(&b, DEVICE);
}

/* ---- compatibility map and indicators ---- */

static int get_compat(bx_req *r, uint32_t *bad) {
  if (r->len != 12)
    return BX_BadLength;
  /* one interpretation a modifier key: any keysym bound to the modifier */
  static const struct {
    uint32_t sym;
    uint8_t mods, vmod, action[4];
  } si[] = {
    {0xff7f, 0xff, VNum, {3, 0, 0, 1 << VNum}},               /* Num_Lock: LockMods */
    {0xfe03, 0xff, VLevel3, {1, 1, 0, 1 << VLevel3}},         /* ISO_Level3_Shift: SetMods */
    {0xffe5, BX_LockMask, 0xff, {3, 0, BX_LockMask, 0}},      /* Caps_Lock */
  };
  enum { NSI = sizeof si / sizeof si[0] };
  int groups = R8(r, 6) & 15, first = R16(r, 8), n = R16(r, 10);
  if (R8(r, 7)) {
    first = 0;
    n = NSI;
  } else if (n && first + n > NSI) {
    *bad = (uint32_t)n;
    return BX_BadValue;
  }
  buf b = {.c = r->c};
  p8(&b, (uint32_t)groups);
  p8(&b, 0);
  p16(&b, (uint32_t)first);
  p16(&b, (uint32_t)n);
  p16(&b, NSI);
  while (b.n < 24 && !b.err)
    p32(&b, 0);
  for (int i = first; i < first + n; i++) {
    p32(&b, si[i].sym);
    p8(&b, si[i].mods);
    p8(&b, 2);                /* AnyOf */
    p8(&b, si[i].vmod);
    p8(&b, 0);
    p8(&b, si[i].action[0]);
    p8(&b, si[i].action[1]);
    p8(&b, real_mods(si[i].action[2], si[i].action[3]));
    p8(&b, si[i].action[2]);
    p8(&b, 0);
    p8(&b, si[i].action[3]);
    p16(&b, 0);
  }
  for (int i = 0; i < 4; i++)
    if (groups >> i & 1)
      p32(&b, 0);
  return finish(&b, DEVICE);
}

/* Caps Lock, Num Lock (lit by the locked modifier), Scroll Lock */
static void put_led(buf *b, int i) {
  static const uint8_t real[3] = {BX_LockMask, 0, 0}, virt[3] = {0, 1 << VNum, 0};
  p8(b, 0);
  p8(b, 0);
  p8(b, 0);
  p8(b, i < 2 ? 4 : 0);      /* UseLocked */
  p8(b, real_mods(real[i], virt[i]));
  p8(b, real[i]);
  p16(b, virt[i]);
  p32(b, 0);
}

static int get_indicators(bx_req *r) {
  buf b = {.c = r->c};
  if (r->data == 12) {
    if (r->len != 8)
      return BX_BadLength;
    p32(&b, indicators(now()));
    return finish(&b, DEVICE);
  }
  if (r->data == 13) {
    if (r->len != 12)
      return BX_BadLength;
    uint32_t which = R32(r, 8);
    p32(&b, which);
    p32(&b, 7);
    int n = 0;
    for (int i = 0; i < 32; i++)
      n += which >> i & 1;
    p8(&b, (uint32_t)n);
    while (b.n < 24 && !b.err)
      p8(&b, 0);
    for (int i = 0; i < 32; i++)
      if (which >> i & 1) {
        if (i < 3)
          put_led(&b, i);
        else
          room(&b, 12);
      }
    return finish(&b, DEVICE);
  }
  if (r->len != 16)
    return BX_BadLength;
  uint32_t name = R32(r, 12);
  int k = -1;
  for (int i = 0; i < 3; i++)
    if (name && name == __bx_atom(led_name[i], (int)strlen(led_name[i]), 1))
      k = i;
  p32(&b, name);
  p8(&b, k >= 0);
  p8(&b, k >= 0 && indicators(now()) >> k & 1);
  p8(&b, k >= 0);
  p8(&b, k >= 0 ? (uint32_t)k : 0xff);
  if (k >= 0)
    put_led(&b, k);
  else
    room(&b, 12);
  p8(&b, 1);
  return finish(&b, DEVICE);
}

/* ---- controls, state, events ---- */

static int get_controls(bx_req *r) {
  if (r->len != 8)
    return BX_BadLength;
  buf b = {.c = r->c};
  p8(&b, 1);         /* mouse keys button */
  p8(&b, 1);         /* groups */
  room(&b, 10);      /* wrap; internal and ignored-lock modifiers: none */
  p16(&b, ctl.delay);
  p16(&b, ctl.interval);
  p16(&b, 300);      /* the rest are the usual defaults of features BX leaves to Windows */
  p16(&b, 300);
  p16(&b, 160);
  p16(&b, 40);
  p16(&b, 30);
  p16(&b, 30);
  p16(&b, 500);
  p16(&b, 0);
  p16(&b, 120);
  room(&b, 6);
  p32(&b, 0);
  p32(&b, 0);
  p32(&b, ctl.enabled);
  memset(room(&b, 32), 0xff, 32);
  return finish(&b, DEVICE);
}

static void controls_event(uint32_t changed, uint32_t toggled) {
  unsigned char ev[32];
  header(ev, EvControls);
  ev[9] = 1;
  bx_put32le(ev + 12, changed);
  bx_put32le(ev + 16, ctl.enabled);
  bx_put32le(ev + 20, toggled);
  ev[26] = 136;      /* this extension's major opcode, SetControls */
  ev[27] = 7;
  send(EvControls, changed, ev, NULL);
}

static int set_controls(bx_req *r, uint32_t *bad) {
  if (r->len != 100)
    return BX_BadLength;
  uint32_t aff = R32(r, 24), en = R32(r, 28), ch = R32(r, 32), old = ctl.enabled, changed = 0;
  if (en & ~aff) {
    *bad = en;
    return BX_BadMatch;
  }
  if (ch & 1) {      /* RepeatKeys: delay and interval */
    if (!R16(r, 36) || !R16(r, 38)) {
      *bad = 0;
      return BX_BadValue;
    }
    ctl.delay = R16(r, 36);
    ctl.interval = R16(r, 38);
    changed |= 1;
  }
  if (ch & 1u << 31)
    ctl.enabled = (old & ~aff) | en;
  if (ctl.enabled != old)
    changed |= 1u << 31;
  if (changed)
    controls_event(changed, ctl.enabled ^ old);
  return 0;
}

static int get_state(bx_req *r) {
  if (r->len != 8)
    return BX_BadLength;
  state s = now();
  uint8_t m = s.base | s.locked;
  buf b = {.c = r->c};
  p8(&b, m);
  p8(&b, s.base);
  p8(&b, 0);
  p8(&b, s.locked);
  room(&b, 6);       /* groups */
  for (int i = 0; i < 5; i++)
    p8(&b, m);
  p8(&b, 0);
  p16(&b, s.buttons);
  return finish(&b, DEVICE);
}

static int select_events(bx_req *r, uint32_t *bad) {
  if (r->len < 16)
    return BX_BadLength;
  uint32_t which = R16(r, 6), clear = R16(r, 8), all = R16(r, 10);
  if (which & ~0xfffu || clear & all || (clear | all) & ~which) {
    *bad = which;
    return BX_BadValue;
  }
  static const uint8_t width[NEV] = {2, 0, 2, 4, 4, 4, 2, 1, 1, 1, 2, 2};
  xkbclient *x = client_of(r->c, 1);
  if (!x)
    return BX_BadAlloc;
  uint32_t sel[NEV];
  memcpy(sel, x->sel, sizeof sel);
  size_t o = 16;
  for (int i = 0; i < NEV; i++) {
    if (!(which >> i & 1))
      continue;
    if (clear >> i & 1) {
      sel[i] = 0;
    } else if (all >> i & 1) {
      sel[i] = 0xffffffffu;
    } else if (i == EvMap) {
      sel[i] = (sel[i] & ~(uint32_t)R16(r, 12)) | (R16(r, 12) & R16(r, 14));
    } else {
      size_t w = width[i];
      if (r->len < o + 2 * w)
        return BX_BadLength;
      uint32_t a = w == 1 ? R8(r, o) : w == 2 ? R16(r, o) : R32(r, o);
      uint32_t v = w == 1 ? R8(r, o + 1) : w == 2 ? R16(r, o + 2) : R32(r, o + 4);
      sel[i] = (sel[i] & ~a) | (a & v);
      o += 2 * w;
    }
  }
  if (r->len != ((o + 3) & ~(size_t)3))
    return BX_BadLength;
  memcpy(x->sel, sel, sizeof sel);
  last = now();
  return 0;
}

static int per_client(bx_req *r, uint32_t *bad) {
  if (r->len != 28)
    return BX_BadLength;
  uint32_t ch = R32(r, 8), v = R32(r, 12);
  if (ch & ~0x1fu || v & ~ch) {
    *bad = ch;
    return ch & ~0x1fu ? BX_BadValue : BX_BadMatch;
  }
  xkbclient *x = client_of(r->c, 1);
  if (!x)
    return BX_BadAlloc;
  x->flags = (x->flags & ~ch) | v;
  buf b = {.c = r->c};
  p32(&b, 0x1f);
  p32(&b, x->flags);
  return finish(&b, DEVICE);
}

void __bx_xkb_map_changed(void) {
  unsigned char ev[32];
  header(ev, EvNewKeyboard);
  ev[9] = DEVICE;
  ev[10] = ev[12] = MINKC;
  ev[11] = ev[13] = 255;
  ev[16] = 1;        /* Keycodes */
  send(EvNewKeyboard, 1, ev, NULL);
  header(ev, EvMap);
  uint32_t ch = PTypes | PSyms | PModMap | PVMods | PVModMap;
  ev[10] = (unsigned char)ch;
  ev[12] = MINKC;
  ev[13] = 255;
  ev[15] = NTYPES;
  for (int i = 16; i < 28; i += 2) {
    int on = i == 16 || i >= 24;
    ev[i] = on ? MINKC : 0;
    ev[i + 1] = on ? NKEYS : 0;
  }
  ev[28] = (1u << NVMODS) - 1;
  send(EvMap, ch, ev, NULL);
}

/* ---- the extension ---- */

static int device_info(bx_req *r) {
  if (r->len != 16)
    return BX_BadLength;
  static const char name[] = "BX core keyboard";
  buf b = {.c = r->c};
  p16(&b, 0);        /* present: no buttons or indicator feedbacks are described */
  p16(&b, 0);
  p16(&b, R16(r, 6) & 0x1f);
  room(&b, 7);
  p8(&b, 1);         /* hasOwnState */
  p16(&b, 0);        /* the default feedbacks */
  p16(&b, 0);
  p16(&b, 0);
  room(&b, 4);
  p16(&b, sizeof name - 1);
  memcpy(room(&b, sizeof name - 1), name, sizeof name - 1);
  return finish(&b, DEVICE);
}

static int bell(bx_req *r, uint32_t *bad) {
  if (r->len != 28)
    return BX_BadLength;
  int pct = (int8_t)R8(r, 10);
  if (pct < -100 || pct > 100) {
    *bad = (uint32_t)pct;
    return BX_BadValue;
  }
  if (!R8(r, 12))    /* eventOnly */
    __bx_host_bell(pct);
  return 0;
}

static int dispatch(bx_req *r, uint32_t *bad) {
  if (r->data == 0) {
    if (r->len != 8)
      return BX_BadLength;
    unsigned char *p = __bx_reply(r->c, 0);
    if (p) {
      p[1] = R16(r, 4) == 1;
      bx_wr16(r->c, p + 8, 1);
      bx_wr16(r->c, p + 10, 0);
    }
    return 0;
  }
  if (r->data == 101) {   /* SetDebuggingFlags: there are none */
    if (r->len < 24)
      return BX_BadLength;
    buf b = {.c = r->c};
    room(&b, 16);
    return finish(&b, 0);
  }
  if (r->len < 8)
    return BX_BadLength;
  uint32_t dev = R16(r, 4);
  if (dev != 0x100 && dev != DEVICE) {
    *bad = 0xff000000u | dev;
    return XKB_ERROR;
  }
  switch (r->data) {
  case 1: return select_events(r, bad);
  case 3: return bell(r, bad);
  case 4: return get_state(r);
  case 5: return r->len == 16 ? 0 : BX_BadLength;   /* LatchLockState: the locks are Windows' */
  case 6: return get_controls(r);
  case 7: return set_controls(r, bad);
  case 8: return get_map(r, bad);
  case 10: return get_compat(r, bad);
  case 12:
  case 13:
  case 15: return get_indicators(r);
  case 17: return get_names(r);
  case 9:            /* SetMap, SetCompatMap, SetIndicatorMap, SetNamedIndicator, SetNames, */
  case 11:           /* SetGeometry, SetDeviceInfo */
  case 14:
  case 16:
  case 18:
  case 20:
  case 25: return BX_BadAccess;
  case 19: {         /* GetGeometry: none */
    if (r->len != 12)
      return BX_BadLength;
    buf b = {.c = r->c};
    p32(&b, R32(r, 8));
    return finish(&b, DEVICE);
  }
  case 21: return per_client(r, bad);
  case 22: {         /* ListComponents: none */
    buf b = {.c = r->c};
    return finish(&b, DEVICE);
  }
  case 23: {         /* GetKbdByName: nothing found */
    buf b = {.c = r->c};
    p8(&b, MINKC);
    p8(&b, 255);
    return finish(&b, DEVICE);
  }
  case 24: return device_info(r);
  }
  return BX_BadRequest;
}

static void client_gone(bx_client *c) {
  for (xkbclient **p = &xclients; *p; p = &(*p)->next)
    if ((*p)->c == c) {
      xkbclient *x = *p;
      *p = x->next;
      free(x);
      return;
    }
}

/* one event code for all events: the layout goes by the second byte */
static const char *const layouts[] = {"4" "11111111" "2",                 /* NewKeyboardNotify */
                                      "4" "112" "1111111111111111" "2",   /* MapNotify */
                                      "4" "111111" "22" "111111" "22",    /* StateNotify */
                                      "4" "112" "444",                    /* ControlsNotify */
                                      "4" "112" "44"};                    /* IndicatorStateNotify */

static const char *layout_of(const unsigned char *ev) { return ev[1] < 5 ? layouts[ev[1]] : NULL; }

const bx_ext __bx_ext_xkb = {.name = "XKEYBOARD", .major = 136, .first_event = XKB_EVENT, .nevents = 1,
                             .first_error = XKB_ERROR, .dispatch = dispatch, .client_gone = client_gone,
                             .layout_of = layout_of};
