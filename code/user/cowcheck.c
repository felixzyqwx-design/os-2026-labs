#include <stdio.h>
#include <ulib.h>
#include <error.h>

static volatile int value __attribute__((aligned(4096))) = 123;
static int status __attribute__((aligned(4096))) = -1;

int main(void)
{
    volatile int local = 19;
    value = 123;
    int child = fork();
    assert(child >= 0);
    if (child == 0)
    {
        assert(value == 123 && local == 19 && status == -1);
        int grandchild = fork();
        assert(grandchild >= 0);
        if (grandchild == 0)
        {
            assert(value == 123 && local == 19);
            value = 345;
            local = 57;
            exit(value + local);
        }
        value = 234;
        local = 38;
        assert(waitpid(grandchild, &status) == 0 && status == 402);
        assert(value == 234 && local == 38);
        exit(21);
    }
    value = 456;
    local = 76;
    assert(waitpid(child, &status) == 0 && status == 21);
    assert(value == 456 && local == 76);
    child = fork();
    assert(child >= 0);
    if (child == 0)
    {
        /* A genuinely read-only text leaf must still reject the store. */
        asm volatile("sw zero, 0(%0)" : : "r"(main) : "memory");
        exit(99);
    }
    assert(waitpid(child, &status) == 0 && status == -E_FAULT);
    cprintf("cowcheck user isolation pass.\n");
    return 0;
}
