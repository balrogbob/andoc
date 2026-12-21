/* Control flow: if/else, loops, break/continue, goto, switch with
 * fallthrough, case ranges, nested switches, computed goto. */
#include "test.h"

static int sw(int x) {
    int r = 0;
    switch (x) {
    case 0: r = 100; break;
    case 1: case 2: r = 200; break;
    case -3: r = 300; break;
    default: r = -1; break;
    }
    return r;
}

static int fall(int x) {
    int r = 0;
    switch (x) {
    case 1: r += 1;
    case 2: r += 10;
    case 3: r += 100; break;
    case 4: r += 1000;
    default: r += 5;
    }
    return r;
}

static int default_mid(int x) {
    int r = 0;
    switch (x) {
    case 1: r = 1; break;
    default: r = 99; break;
    case 2: r = 2; break;
    case 3: r = 3;
    }
    return r;
}

static int ranges(int x) {
    switch (x) {
    case 1 ... 5: return 1;
    case 10 ... 20: return 2;
    case -10 ... -5: return 3;
    case 100: return 4;
    }
    return 0;
}

static int nested_sw(int a, int b) {
    int r = 0;
    switch (a) {
    case 0:
        switch (b) {
        case 0: r = 1; break;
        case 1: r = 2; break;
        }
        r += 10;
        break;
    case 1:
        switch (b) {
        default: r = 3; break;
        }
        break;
    }
    return r;
}

static int loop_break_continue(void) {
    int i, sum = 0;
    for (i = 0; i < 100; i++) {
        if (i % 2) continue;
        if (i > 10) break;
        sum += i;
    }
    return sum;
}

static int nested_break(void) {
    int i, j, count = 0;
    for (i = 0; i < 5; i++) {
        for (j = 0; j < 5; j++) {
            if (j == 3) break;
            count++;
        }
        if (i == 3) break;
    }
    return count;
}

static int do_while(int n) {
    int c = 0;
    do {
        c++;
        n /= 2;
    } while (n > 0);
    return c;
}

static int do_while_once(void) {
    int c = 0;
    do c = 42; while (0);
    return c;
}

static int while_loop(int n) {
    int s = 0;
    while (n) {
        s += n;
        n--;
    }
    return s;
}

static int for_multi(void) {
    int i, j, s = 0;
    for (i = 0, j = 10; i < j; i++, j--) s += j - i;
    return s;
}

static int goto_fwd(int x) {
    if (x > 0) goto pos;
    return -1;
pos:
    return 1;
}

static int goto_loop(void) {
    int i = 0, s = 0;
top:
    s += i;
    i++;
    if (i < 5) goto top;
    return s;
}

static int goto_out_of_nest(void) {
    int i, j;
    for (i = 0; i < 10; i++)
        for (j = 0; j < 10; j++)
            if (i * j == 42) goto done;
    return -1;
done:
    return i * 100 + j;
}

static int computed(int sel) {
    static void *tbl[] = { &&l_a, &&l_b, &&l_c };
    void *p;
    if (sel < 0 || sel > 2) return -1;
    p = tbl[sel];
    goto *p;
l_a:
    return 10;
l_b:
    return 20;
l_c:
    return 30;
}

static int computed_loop(void) {
    static const void *jump[] = { &&inc, &&dbl, &&end };
    int x = 1, steps = 0;
    const void *p = jump[0];
    goto *p;
inc:
    x += 3;
    steps++;
    p = jump[1];
    goto *p;
dbl:
    x *= 2;
    steps++;
    if (x < 50) { p = jump[0]; goto *p; }
    p = jump[2];
    goto *p;
end:
    return x * 10 + steps;
}

static int switch_char(char c) {
    switch (c) {
    case 'a': return 1;
    case 'b': return 2;
    case '\n': return 3;
    case '\0': return 4;
    }
    return 0;
}

static int switch_long(long v) {
    switch (v) {
    case 0x100000000L: return 1;
    case -1L: return 2;
    case 3000000000L: return 3;
    default: return 0;
    }
}

static int switch_unsigned(unsigned int u) {
    switch (u) {
    case 0xFFFFFFFFu: return 1;
    case 0x80000000u: return 2;
    }
    return 0;
}

static int empty_switch_body(int x) {
    switch (x) {
    }
    return x;
}

static int switch_no_default(int x) {
    int r = 7;
    switch (x) {
    case 1: r = 1;
    }
    return r;
}

static int if_chain(int x) {
    if (x < 0) return -1;
    else if (x == 0) return 0;
    else if (x < 10) return 1;
    else return 2;
}

static int if_dangling(int a, int b) {
    int r = 0;
    if (a)
        if (b) r = 1;
        else r = 2;
    return r;
}

static int continue_in_switch(void) {
    int i, s = 0;
    for (i = 0; i < 6; i++) {
        switch (i) {
        case 2: continue;
        case 4: break;
        default: s += 10;
        }
        s += 1;
    }
    return s;
}

static int label_block_end(int x) {
    if (x) goto end;
    x = 5;
end:
    {
        int y = x;
        return y;
    }
}

static int jump_back_and_forth(void) {
    int n = 0;
    goto start;
mid:
    n += 10;
    goto after;
start:
    n += 1;
    goto mid;
after:
    return n;
}

static int compound_stmt_scope(void) {
    int x = 1;
    {
        int x = 2;
        {
            x += 3;
        }
        if (x != 5) return -1;
    }
    return x;
}

static int for_decl(void) {
    int s = 0;
    for (int i = 0; i < 4; i++) s += i;
    for (int i = 10; i > 8; i--) s += i;
    return s;
}

static int loop_empty_body(void) {
    int i = 0;
    while (i++ < 7)
        ;
    return i;
}

/* Case values that don't fit a signed 32-bit immediate (NTSTATUS-style
 * codes, unsigned long long values): the compiler must keep them 64-bit
 * even when it is itself built for a host where long is 32 bits. */
static int big_cases(unsigned long long v) {
    switch (v) {
    case 0xC0000005ULL: return 1;
    case 0x80000000ULL: return 2;
    case 0xFFFFFFFFULL: return 3;
    case 0x123456789ULL: return 4;
    case 0xFFFFFFFFFFFFFFFFULL: return 5;
    default: return 0;
    }
}

static int big_cases_u32(unsigned int v) {
    switch (v) {
    case 0xC00000FDu: return 1;
    case 0x80045430u ... 0x80045432u: return 2;
    case 7: return 3;
    default: return 0;
    }
}

int main(void) {
    ASSERT(100, sw(0));
    ASSERT(200, sw(1));
    ASSERT(200, sw(2));
    ASSERT(300, sw(-3));
    ASSERT(-1, sw(77));
    ASSERT(111, fall(1));
    ASSERT(110, fall(2));
    ASSERT(100, fall(3));
    ASSERT(1005, fall(4));
    ASSERT(5, fall(9));
    ASSERT(1, default_mid(1));
    ASSERT(2, default_mid(2));
    ASSERT(3, default_mid(3));
    ASSERT(99, default_mid(4));
    ASSERT(1, ranges(1));
    ASSERT(1, ranges(5));
    ASSERT(0, ranges(6));
    ASSERT(2, ranges(15));
    ASSERT(3, ranges(-7));
    ASSERT(4, ranges(100));
    ASSERT(0, ranges(-11));
    ASSERT(11, nested_sw(0, 0));
    ASSERT(12, nested_sw(0, 1));
    ASSERT(10, nested_sw(0, 2));
    ASSERT(3, nested_sw(1, 0));
    ASSERT(0, nested_sw(2, 0));
    ASSERT(30, loop_break_continue());
    ASSERT(12, nested_break());
    ASSERT(1, do_while(0));
    ASSERT(4, do_while(9));
    ASSERT(42, do_while_once());
    ASSERT(55, while_loop(10));
    ASSERT(0, while_loop(0));
    ASSERT(30, for_multi());
    ASSERT(1, goto_fwd(5));
    ASSERT(-1, goto_fwd(-5));
    ASSERT(10, goto_loop());
    ASSERT(607, goto_out_of_nest());
    ASSERT(10, computed(0));
    ASSERT(20, computed(1));
    ASSERT(30, computed(2));
    ASSERT(-1, computed(3));
    ASSERT(506, computed_loop());
    ASSERT(1, switch_char('a'));
    ASSERT(2, switch_char('b'));
    ASSERT(3, switch_char('\n'));
    ASSERT(4, switch_char('\0'));
    ASSERT(0, switch_char('z'));
    ASSERT(1, switch_long(0x100000000L));
    ASSERT(2, switch_long(-1L));
    ASSERT(3, switch_long(3000000000L));
    ASSERT(0, switch_long(5L));
    ASSERT(1, switch_unsigned(0xFFFFFFFFu));
    ASSERT(2, switch_unsigned(0x80000000u));
    ASSERT(0, switch_unsigned(0u));
    ASSERT(5, empty_switch_body(5));
    ASSERT(1, switch_no_default(1));
    ASSERT(7, switch_no_default(2));
    ASSERT(-1, if_chain(-5));
    ASSERT(0, if_chain(0));
    ASSERT(1, if_chain(5));
    ASSERT(2, if_chain(20));
    ASSERT(1, if_dangling(1, 1));
    ASSERT(2, if_dangling(1, 0));
    ASSERT(0, if_dangling(0, 1));
    ASSERT(45, continue_in_switch());
    ASSERT(5, label_block_end(0));
    ASSERT(1, label_block_end(1));
    ASSERT(11, jump_back_and_forth());
    ASSERT(1, compound_stmt_scope());
    ASSERT(25, for_decl());
    ASSERT(8, loop_empty_body());
    ASSERT(1, big_cases(0xC0000005ULL));
    ASSERT(2, big_cases(0x80000000ULL));
    ASSERT(3, big_cases(0xFFFFFFFFULL));
    ASSERT(4, big_cases(0x123456789ULL));
    ASSERT(5, big_cases(~0ULL));
    ASSERT(0, big_cases(0xFFFFFFFFC0000005ULL));
    ASSERT(0, big_cases(5));
    ASSERT(1, big_cases_u32(0xC00000FDu));
    ASSERT(2, big_cases_u32(0x80045431u));
    ASSERT(3, big_cases_u32(7));
    ASSERT(0, big_cases_u32(0x80045433u));
    printf("OK\n");
    return 0;
}
