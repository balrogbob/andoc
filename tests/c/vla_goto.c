/* Jumps out of VLA scopes release the VLA storage (C11 6.2.4): goto backward
 * or forward out of a block that declares a VLA, goto back past a declaration
 * in the same block, jumps out of nested VLA scopes, labels that follow a live
 * VLA, computed goto to labels inside and outside VLA scopes, and break and
 * continue in loops with VLAs. Each loop runs far more iterations than the
 * stack can hold if storage leaked, so a leak shows up as a crash. */
#include "test.h"

/* goto out of the block that declares the VLA, back to a label before it. */
static long jump_out_of_block(int n) {
    long s = 0;
    int i = 0;
again:
    {
        int v[n];
        v[0] = i;
        v[n - 1] = i + 1;
        s += v[0] + v[n - 1];
        if (++i < 2000000)
            goto again;
    }
    return s;
}

/* Same block: jump back to a label before the VLA declaration. */
static long jump_back_in_block(int n) {
    long s = 0;
    int i = 0;
    {
    L1:
        if (i >= 300000)
            goto done;
        {
            int b[n];
            b[0] = i;
            s += b[0];
            i++;
            goto L1;
        }
    }
done:
    return s;
}

/* A label after a live VLA: the jump comes from a deeper VLA scope and
 * must keep the outer VLA alive. */
static long label_after_live_vla(int n) {
    long s = 0;
    int k = 0;
    int a[n];
    a[0] = 1;
mid:
    {
        int c[n + 5];
        c[0] = 2;
        s += c[0];
        if (++k < 200000)
            goto mid;
    }
    s += a[0];
    return s;
}

/* Several nested VLAs, jumping out of all of them to a label in a loop body. */
static long jump_out_of_nested(int n) {
    long s = 0;
    int i;
    for (i = 0; i < 100000; i++) {
        int x[n];
        x[0] = i;
        {
            int y[n + 1];
            y[0] = x[0];
            if (y[0] % 2 == 0) {
                int z[n + 2];
                z[0] = 1;
                s += z[0];
                goto next;
            }
            s += y[0];
        }
    next:
        s += 1;
    }
    return s;
}

/* Computed goto (GNU extension) between labels inside a VLA scope. */
static long computed_goto(int n) {
    static void *tab[2];
    long s = 0;
    int i = 0;
    tab[0] = &&zero;
    tab[1] = &&one;
loop : {
    int v[n];
    v[0] = i;
    if (i == 150000)
        return s;
    i++;
    s += v[0] & 1;
    goto *tab[v[0] & 1];
}
zero:
    s += 10;
    goto loop;
one:
    s += 100;
    goto loop;
}

/* break and continue with a VLA declared in the loop body. */
static long loop_break_continue(int n) {
    long s = 0;
    int i;
    for (i = 0; i < 300000; i++) {
        int q[n];
        q[0] = i;
        if (i & 1)
            continue;
        if (i > 299990)
            break;
        s += q[0];
    }
    return s;
}

/* A VLA that is still in scope when a jump lands on a label after it, from
 * within the same scope (no leak across iterations). */
static long same_scope_backward(int n) {
    long s = 0;
    int i = 0;
    {
        int w[n];
        w[0] = 0;
    top:
        w[0] += 1;
        s += w[0];
        if (++i < 100000)
            goto top;
    }
    return s;
}

int main(void) {
    ASSERT(4000000000000L, jump_out_of_block(512));
    ASSERT(44999850000L, jump_back_in_block(512));
    ASSERT(400001L, label_after_live_vla(64));
    ASSERT(2500150000L, jump_out_of_nested(256));
    ASSERT(8325000L, computed_goto(4));
    ASSERT(22498650020L, loop_break_continue(300));
    ASSERT(5000050000L, same_scope_backward(16));
    printf("OK\n");
    return 0;
}
