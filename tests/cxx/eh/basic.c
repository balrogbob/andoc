#include "eh.h"

static int depth_seen;

static NOINLINE int deep(int n) {
  if (n == 0)
    throw_int(42);
  int r = deep(n - 1) + 1;
  depth_seen++;
  return r;
}

static NOINLINE void frames(void) {
  TRY {
    deep(200);
    puts("not reached");
  } CATCH(_ZTIi, printf("int %d, %d frames returned\n", *(int *)e, depth_seen);)
}

// Cleanups run in order, innermost first.
static NOINLINE void clean(int n) {
  TRY {
    if (n == 0)
      throw_long(7);
    clean(n - 1);
  } CLEANUP(printf("cleanup %d\n", n);)
}

static NOINLINE void order(void) {
  TRY {
    clean(4);
  } CATCH(_ZTIl, printf("long %ld\n", *(long *)e);)
}

static NOINLINE void nested(int what) {
  void *p;
  int s;
  __andoc_try {
    __andoc_try {
      __andoc_try {
        if (what == 0)
          throw_int(1);
        else if (what == 1)
          throw_long(2);
        else if (what == 2)
          throw_double(3);
        puts("nothing thrown");
      } __andoc_catch(p, s; _ZTIi;) {
        int *e = __cxa_begin_catch(p);
        printf("inner int %d\n", *e);
        __cxa_end_catch();
      }
    } __andoc_catch(p, s; ; cleanup) {
      printf("cleanup, selector %s\n", s == __andoc_sel(_ZTIl) ? "long" : s == __andoc_sel(_ZTId) ? "double" : "?");
      __andoc_resume;
    }
  } __andoc_catch(p, s; _ZTIl, _ZTId;) {
    if (s == __andoc_sel(_ZTIl)) {
      printf("outer long %ld\n", *(long *)__cxa_begin_catch(p));
    } else {
      printf("outer double %g\n", *(double *)__cxa_begin_catch(p));
    }
    __cxa_end_catch();
  }
  puts("after");
}

static NOINLINE void rethrow(void) {
  TRY {
    TRY {
      throw_int(5);
    } __andoc_catch(eh_p_, eh_s_; 0;) {
      __cxa_begin_catch(eh_p_);
      puts("caught, throwing it again");
      TRY {
        __cxa_rethrow();
      } CLEANUP(__cxa_end_catch();)
    } }
  } CATCH(_ZTIi, printf("again %d\n", *(int *)e);)
}

static NOINLINE void from_handler(void) {
  TRY {
    TRY {
      throw_int(6);
    } __andoc_catch(eh_p_, eh_s_; _ZTIi;) {
      int v = *(int *)__cxa_begin_catch(eh_p_);
      TRY {
        throw_long(v * 10);
      } CLEANUP(__cxa_end_catch();)
    } }
  } CATCH(_ZTIl, printf("from the handler %ld\n", *(long *)e);)
}

static NOINLINE void dtor(int x) {
  TRY {
    if (x)
      throw_int(100 + x);
  } CATCH(_ZTIi, printf("inside the cleanup: %d\n", *(int *)e);)
}

// A cleanup that throws and catches while an exception is on its way.
static NOINLINE void from_cleanup(void) {
  TRY {
    TRY {
      throw_long(8);
    } CLEANUP(dtor(3);)
  } CATCH(_ZTIl, printf("still %ld\n", *(long *)e);)
}

static NOINLINE int loop(void) {
  int sum = 0;
  for (int i = 0; i < 10; i++) {
    TRY {
      if (i % 3 == 0)
        throw_int(i);
      if (i == 7)
        break;
      sum += 100;
    } CATCH(_ZTIi, sum += *(int *)e; if (i == 3) { __cxa_end_catch(); continue; })
    sum += 1000;
  }
  return sum;
}

static NOINLINE int returns(int i) {
  TRY {
    if (i)
      throw_int(i);
    return -1;
  } __andoc_catch(eh_p_, eh_s_; 0;) {
    int v = *(int *)__cxa_begin_catch(eh_p_);
    __cxa_end_catch();
    return v;
  } }
}

// A resume in the body of an ND_TRY within the handler leaves both.
static NOINLINE void resume_inside(void) {
  void *p, *p2;
  int s, s2;
  __andoc_try {
    __andoc_try {
      throw_int(9);
    } __andoc_catch(p, s; ; cleanup) {
      __andoc_try {
        returns(0);
        __andoc_resume;
      } __andoc_catch(p2, s2; 0;) {
        puts("wrong handler");
      }
    }
  } __andoc_catch(p, s; _ZTIi;) {
    printf("resumed %d\n", *(int *)__cxa_begin_catch(p));
    __cxa_end_catch();
  }
}

static NOINLINE int in_expression(int a) {
  return a * 1000 + ({
    int r = 1;
    TRY {
      throw_int(a);
    } CATCH(_ZTIi, r = *(int *)e * 2;)
    r;
  }) + returns(a);
}

int main(void) {
  frames();
  order();
  for (int i = 0; i < 4; i++)
    nested(i);
  rethrow();
  from_handler();
  from_cleanup();
  printf("loop %d\n", loop());
  printf("returns %d %d\n", returns(0), returns(12));
  resume_inside();
  printf("expression %d\n", in_expression(4));
  return 0;
}
