#include <defs.h>
#include <stdio.h>
#include <syscall.h>
#include <unistd.h>

struct print_buffer {
    char bytes[SYS_PUTC_BATCH_MAX];
    size_t used;
    int count;
};

static void
flush_print_buffer(struct print_buffer *buffer) {
    sys_putc_batch(buffer->bytes, buffer->used);
    buffer->used = 0;
}

static void
cputch(int c, void *data) {
    struct print_buffer *buffer = data;
    buffer->bytes[buffer->used++] = (char)c;
    buffer->count++;
    if (buffer->used == sizeof(buffer->bytes))
        flush_print_buffer(buffer);
}

/* *
 * vcprintf - format a string and writes it to stdout
 *
 * The return value is the number of characters which would be
 * written to stdout.
 *
 * Call this function if you are already dealing with a va_list.
 * Or you probably want cprintf() instead.
 * */
int
vcprintf(const char *fmt, va_list ap) {
    struct print_buffer buffer = { .used = 0, .count = 0 };
    vprintfmt(cputch, &buffer, fmt, ap);
    flush_print_buffer(&buffer);
    return buffer.count;
}

/* *
 * cprintf - formats a string and writes it to stdout
 *
 * The return value is the number of characters which would be
 * written to stdout.
 * */
int
cprintf(const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    int cnt = vcprintf(fmt, ap);
    va_end(ap);

    return cnt;
}

/* *
 * cputs- writes the string pointed by @str to stdout and
 * appends a newline character.
 * */
int
cputs(const char *str) {
    return cprintf("%s\n", str);
}

