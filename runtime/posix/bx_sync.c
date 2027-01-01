/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_sync.c - BX: the SYNC extension 3.0: counters, Await and alarms. There
 * are no system counters. */
#include <stdlib.h>
#include <string.h>
#include "bx_internal.h"

#define SYNC_EVENT 73        /* CounterNotify, AlarmNotify */
#define SYNC_ERROR 141       /* BadCounter, BadAlarm */

typedef struct counter {
  bx_xres x;
  int64_t v;
} counter;

enum { PositiveTransition, NegativeTransition, PositiveComparison, NegativeComparison };

typedef struct trigger {
  uint32_t counter;          /* 0: None */
  int64_t wait;
  int test;
} trigger;

typedef struct alarm_ {
  bx_xres x;
  struct alarm_ *next;
  trigger t;
  uint32_t value_type;
  int64_t value, delta;
  int state;                 /* 0 active, 1 inactive, 2 destroyed */
  uint8_t events;
} alarm_t_;
static alarm_t_ *alarms;

/* a client blocked in Await */
typedef struct waiter {
  struct waiter *next;
  bx_client *c;
  int n;
  struct {
    trigger t;
    int64_t threshold;
  } w[];
} waiter;
static waiter *waiters;

static int64_t rd64(bx_req *r, size_t o) { return (int64_t)((uint64_t)R32(r, o) << 32 | R32(r, o + 4)); }

static void ev64(unsigned char *p, int64_t v) {
  bx_put32le(p, (uint32_t)((uint64_t)v >> 32));
  bx_put32le(p + 4, (uint32_t)v);
}

static int add64(int64_t a, int64_t b, int64_t *out) {   /* 0 on overflow */
  if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
    return 0;
  *out = a + b;
  return 1;
}

/* does t fire when its counter goes from a to b? (a == b: is it true now?) */
static int fires(const trigger *t, int64_t a, int64_t b) {
  switch (t->test) {
  case PositiveTransition: return a < t->wait && b >= t->wait;
  case NegativeTransition: return a > t->wait && b <= t->wait;
  case PositiveComparison: return b >= t->wait;
  default: return b <= t->wait;
  }
}

static void alarm_event(alarm_t_ *a, int64_t cv) {
  if (!a->events || !a->x.r.owner)
    return;
  unsigned char ev[32] = {SYNC_EVENT + 1, 1};
  bx_put32le(ev + 4, a->x.r.id);
  ev64(ev + 8, cv);
  ev64(ev + 16, a->t.wait);
  bx_put32le(ev + 24, __bx_time());
  ev[28] = (unsigned char)a->state;
  __bx_event(a->x.r.owner, ev);
}

/* the alarm went off: report it and step to the next value */
static void alarm_fire(alarm_t_ *a, int64_t cv) {
  int64_t old = a->t.wait;
  int comparison = a->t.test >= PositiveComparison;
  if (!a->t.counter || (comparison && a->delta == 0)) {
    a->state = 1;
  } else if (a->delta) {
    int64_t w = a->t.wait;
    do {
      if (!add64(w, a->delta, &w)) {
        a->state = 1;
        w = old;
        break;
      }
    } while (a->t.test == PositiveComparison ? cv >= w : a->t.test == NegativeComparison ? cv <= w : a->delta > 0 ? cv >= w : cv <= w);
    int64_t next = w;
    a->t.wait = old;
    alarm_event(a, cv);      /* carries the value that was reached */
    a->t.wait = next;
    return;
  }
  alarm_event(a, cv);
}

/* wakes w if one of its conditions holds; gone: this counter is being destroyed */
static int waiter_check(waiter *w, uint32_t changed, int64_t a, int64_t b, uint32_t gone) {
  int hit = 0;
  for (int i = 0; i < w->n && !hit; i++) {
    uint32_t id = w->w[i].t.counter;
    hit = !id || id == gone || (changed && id == changed && fires(&w->w[i].t, a, b));
    if (!hit && !changed && !gone) {
      counter *c = __bx_lookup(id, BX_RES_COUNTER);
      hit = !c || (w->w[i].t.test >= PositiveComparison && fires(&w->w[i].t, c->v, c->v));
    }
  }
  if (!hit)
    return 0;
  /* CounterNotify for every condition past its threshold */
  unsigned char evs[16][32];
  int n = 0;
  for (int i = 0; i < w->n && n < 16; i++) {
    counter *c = __bx_lookup(w->w[i].t.counter, BX_RES_COUNTER);
    int64_t v = c ? c->v : b, diff = v - w->w[i].t.wait;
    int down = w->w[i].t.test == NegativeTransition || w->w[i].t.test == NegativeComparison;
    int dead = w->w[i].t.counter && w->w[i].t.counter == gone;
    if (!w->w[i].t.counter || (!dead && !(down ? diff <= w->w[i].threshold : diff >= w->w[i].threshold)))
      continue;
    unsigned char *ev = evs[n++];
    memset(ev, 0, 32);
    ev[0] = SYNC_EVENT;
    bx_put32le(ev + 4, w->w[i].t.counter);
    ev64(ev + 8, w->w[i].t.wait);
    ev64(ev + 16, v);
    bx_put32le(ev + 24, __bx_time());
    ev[30] = (unsigned char)dead;
  }
  for (int i = 0; i < n; i++) {
    evs[i][28] = (unsigned char)(n - 1 - i);
    __bx_event(w->c, evs[i]);
  }
  w->c->waiting = 0;
  SetEvent(__bx_wake);       /* its next requests may be here already */
  return 1;
}

static void run(uint32_t changed, int64_t a, int64_t b, uint32_t gone) {
  for (waiter **p = &waiters; *p;) {
    waiter *w = *p;
    if (waiter_check(w, changed, a, b, gone)) {
      *p = w->next;
      free(w);
    } else {
      p = &w->next;
    }
  }
}

static void set_value(counter *c, int64_t v) {
  int64_t old = c->v;
  c->v = v;
  for (alarm_t_ *a = alarms; a; a = a->next)
    if (a->state == 0 && a->t.counter == c->x.r.id && fires(&a->t, old, v))
      alarm_fire(a, v);
  run(c->x.r.id, old, v, 0);
}

static void counter_destroy(bx_xres *x) {
  counter *c = (counter *)x;
  for (alarm_t_ *a = alarms; a; a = a->next)
    if (a->t.counter == x->r.id) {
      a->state = 1;
      alarm_event(a, c->v);
      a->t.counter = 0;
    }
  run(0, c->v, c->v, x->r.id);
  free(c);
}

static void alarm_destroy(bx_xres *x) {
  alarm_t_ *a = (alarm_t_ *)x;
  for (alarm_t_ **p = &alarms; *p; p = &(*p)->next)
    if (*p == a) {
      *p = a->next;
      break;
    }
  free(a);
}

static counter *counter_get(uint32_t id, uint32_t *bad) {
  counter *c = __bx_lookup(id, BX_RES_COUNTER);
  if (!c)
    *bad = id;
  return c;
}

static int await(bx_req *r, uint32_t *bad) {
  if (r->len < 4 + 28 || (r->len - 4) % 28)
    return r->len == 4 ? BX_BadValue : BX_BadLength;
  int n = (int)((r->len - 4) / 28);
  waiter *w = calloc(1, sizeof *w + sizeof w->w[0] * (size_t)n);
  if (!w)
    return BX_BadAlloc;
  w->c = r->c;
  w->n = n;
  int err = 0;
  for (int i = 0; i < n && !err; i++) {
    size_t o = 4 + 28 * (size_t)i;
    uint32_t id = R32(r, o), vt = R32(r, o + 4), test = R32(r, o + 16);
    counter *c = id ? counter_get(id, bad) : NULL;
    if (id && !c) {
      err = SYNC_ERROR;
    } else if (vt > 1 || test > 3) {
      *bad = vt > 1 ? vt : test;
      err = BX_BadValue;
    }
    w->w[i].t = (trigger){id, rd64(r, o + 8), (int)test};
    if (!err && vt == 1 && c && !add64(c->v, w->w[i].t.wait, &w->w[i].t.wait)) {
      *bad = R32(r, o + 8);
      err = BX_BadValue;
    }
    w->w[i].threshold = rd64(r, o + 20);
  }
  if (err || waiter_check(w, 0, 0, 0, 0)) {
    free(w);
    return err;
  }
  w->next = waiters;
  waiters = w;
  r->c->waiting = 1;         /* no more requests of it are served until then */
  return 0;
}

static int alarm_change(bx_req *r, alarm_t_ *a, size_t off, uint32_t *bad) {
  uint32_t mask = R32(r, 8);
  if (mask & ~0x3fu) {
    *bad = mask;
    return BX_BadValue;
  }
  static const uint8_t words[6] = {1, 1, 2, 1, 2, 1};
  size_t need = off;
  for (int i = 0; i < 6; i++)
    if (mask >> i & 1)
      need += 4u * words[i];
  if (r->len != need)
    return BX_BadLength;
  alarm_t_ n = *a;
  for (int i = 0; i < 6; i++) {
    if (!(mask >> i & 1))
      continue;
    uint32_t v = R32(r, off);
    static const uint8_t max[6] = {0, 1, 0, 3, 0, 1};
    if (max[i] && v > max[i]) {
      *bad = v;
      return BX_BadValue;
    }
    switch (i) {
    case 0:
      if (v && !counter_get(v, bad))
        return SYNC_ERROR;
      n.t.counter = v;
      break;
    case 1: n.value_type = v; break;
    case 2: n.value = rd64(r, off); break;
    case 3: n.t.test = (int)v; break;
    case 4: n.delta = rd64(r, off); break;
    case 5: n.events = (uint8_t)v; break;
    }
    off += 4u * words[i];
  }
  /* the delta must go the test's way */
  if (n.t.test == PositiveTransition || n.t.test == PositiveComparison ? n.delta < 0 : n.delta > 0)
    return BX_BadMatch;
  counter *c = __bx_lookup(n.t.counter, BX_RES_COUNTER);
  if (mask & 7) {
    n.t.wait = n.value;
    if (n.value_type == 1 && c && !add64(c->v, n.value, &n.t.wait)) {
      *bad = (uint32_t)((uint64_t)n.value >> 32);
      return BX_BadValue;
    }
  }
  n.state = 0;
  n.x = a->x;
  n.next = a->next;
  *a = n;
  return 0;
}

static int dispatch(bx_req *r, uint32_t *bad) {
  bx_client *c = r->c;
  /* request sizes; 0: variable */
  static const uint8_t len[14] = {8, 4, 16, 16, 16, 8, 8, 0, 0, 0, 8, 8, 12, 8};
  if (r->data >= 14)
    return BX_BadRequest;
  if (len[r->data] ? r->len != len[r->data] : r->data != 7 && r->len < 12)
    return BX_BadLength;
  uint32_t id = r->len >= 8 ? R32(r, 4) : 0;
  unsigned char *p;
  counter *k = NULL;
  alarm_t_ *a = NULL;
  if (r->data >= 3 && r->data <= 6 && !(k = counter_get(id, bad)))
    return SYNC_ERROR;
  if (r->data >= 9 && r->data <= 11 && !(a = __bx_lookup(id, BX_RES_ALARM))) {
    *bad = id;
    return SYNC_ERROR + 1;
  }
  if ((r->data == 2 || r->data == 8) && !__bx_id_ok(c, id)) {
    *bad = id;
    return BX_BadIDChoice;
  }
  switch (r->data) {
  case 0:
    p = __bx_reply(c, 0);
    if (p)
      p[8] = 3;
    return 0;
  case 1:
    __bx_reply(c, 0);
    return 0;
  case 2:
    k = calloc(1, sizeof *k);
    if (!k)
      return BX_BadAlloc;
    k->v = rd64(r, 8);
    if (__bx_xres_add(c, &k->x, id, BX_RES_COUNTER, counter_destroy) < 0) {
      free(k);
      return BX_BadAlloc;
    }
    return 0;
  case 3: set_value(k, rd64(r, 8)); return 0;
  case 4: {
    int64_t v;
    if (!add64(k->v, rd64(r, 8), &v)) {
      *bad = R32(r, 8);
      return BX_BadValue;
    }
    set_value(k, v);
    return 0;
  }
  case 5:
    p = __bx_reply(c, 0);
    if (p) {
      bx_wr32(c, p + 8, (uint32_t)((uint64_t)k->v >> 32));
      bx_wr32(c, p + 12, (uint32_t)k->v);
    }
    return 0;
  case 6: __bx_xres_free(&k->x); return 0;
  case 7: return await(r, bad);
  case 8:
  case 9: {
    if (r->data == 8) {
      a = calloc(1, sizeof *a);
      if (!a)
        return BX_BadAlloc;
      a->t.test = PositiveComparison;
      a->delta = 1;
      a->events = 1;
    }
    int err = alarm_change(r, a, 12, bad);
    if (r->data == 8) {
      if (!err && __bx_xres_add(c, &a->x, id, BX_RES_ALARM, alarm_destroy) < 0)
        err = BX_BadAlloc;
      if (err) {
        free(a);
        return err;
      }
      a->next = alarms;
      alarms = a;
    }
    if (err)
      return err;
    k = __bx_lookup(a->t.counter, BX_RES_COUNTER);
    if (!k)
      alarm_fire(a, 0);      /* no counter: at once, and inactive */
    else if (a->t.test >= PositiveComparison && fires(&a->t, k->v, k->v))
      alarm_fire(a, k->v);
    return 0;
  }
  case 10:
    p = __bx_reply(c, 8);
    if (p) {
      bx_wr32(c, p + 8, a->t.counter);
      bx_wr32(c, p + 12, 0); /* Absolute: the value waited for */
      bx_wr32(c, p + 16, (uint32_t)((uint64_t)a->t.wait >> 32));
      bx_wr32(c, p + 20, (uint32_t)a->t.wait);
      bx_wr32(c, p + 24, (uint32_t)a->t.test);
      bx_wr32(c, p + 28, (uint32_t)((uint64_t)a->delta >> 32));
      bx_wr32(c, p + 32, (uint32_t)a->delta);
      p[36] = a->events;
      p[37] = (unsigned char)a->state;
    }
    return 0;
  case 11:
    k = __bx_lookup(a->t.counter, BX_RES_COUNTER);
    a->state = 2;
    alarm_event(a, k ? k->v : 0);
    __bx_xres_free(&a->x);
    return 0;
  case 12: return 0;         /* SetPriority: clients are served in turn */
  }
  __bx_reply(c, 0);          /* GetPriority */
  return 0;
}

static void client_gone(bx_client *c) {
  for (waiter **p = &waiters; *p; p = &(*p)->next)
    if ((*p)->c == c) {
      waiter *w = *p;
      *p = w->next;
      free(w);
      return;
    }
}

static const char *const layouts[] = {"444444211", "4444441111"};

const bx_ext __bx_ext_sync = {.name = "SYNC", .major = 139, .first_event = SYNC_EVENT, .nevents = 2,
                              .first_error = SYNC_ERROR, .dispatch = dispatch, .client_gone = client_gone,
                              .ev_layout = layouts};
