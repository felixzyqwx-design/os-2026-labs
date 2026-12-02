#include <stdio.h>
#include <ulib.h>

int zero;

int
main(void) {
    int quotient, numerator = 1, denominator = zero;
    /* C division by zero is undefined; test the RV64 instruction directly. */
    asm volatile("divw %0,%1,%2" : "=r"(quotient) : "r"(numerator), "r"(denominator));
    cprintf("value is %d.\n", quotient);
    panic("FAIL: T.T\n");
}

