#include <elf.h>
#include <error.h>
#include <stdio.h>
#include <ulib.h>

#define ENTRY_ADDRESS 0x00800000

static struct {
    struct elfhdr header;
    struct proghdr segment;
    uint32_t instructions[3];
} image = {
    .header = {
        .e_magic = ELF_MAGIC, .e_elf = {2, 1, 1}, .e_type = 2, .e_machine = 243,
        .e_version = 1, .e_entry = ENTRY_ADDRESS, .e_phoff = sizeof(struct elfhdr),
        .e_ehsize = sizeof(struct elfhdr), .e_phentsize = sizeof(struct proghdr), .e_phnum = 1,
    },
    .segment = {
        .p_type = ELF_PT_LOAD, .p_flags = ELF_PF_R | ELF_PF_X,
        .p_offset = sizeof(struct elfhdr) + sizeof(struct proghdr), .p_va = ENTRY_ADDRESS,
        .p_filesz = 3 * sizeof(uint32_t), .p_memsz = 3 * sizeof(uint32_t), .p_align = 1,
    },
    /* addi a0,zero,1; addi a1,zero,42; ecall (SYS_exit with code 42). */
    .instructions = {0x00100513, 0x02a00593, 0x00000073},
};

static void check_image(size_t size, int expected, bool bad_magic)
{
    int child = fork();
    assert(child >= 0);
    if (child == 0)
    {
        if (bad_magic)
            image.header.e_magic = 0;
        int pid = getpid();
        assert(pid > 0);
        exec("replacement", 11, &image, size);
        panic("exec returned to old image");
    }
    int code = 0;
    assert(waitpid(child, &code) == 0 && code == expected);
}

int main(void)
{
    assert(exec("invalid", 7, (void *)0x80000000, 16) == -E_INVAL);
    check_image(sizeof(image), 42, 0);
    check_image(sizeof(struct elfhdr) - 1, -E_INVAL_ELF, 0);
    check_image(sizeof(image), -E_INVAL_ELF, 1);
    cprintf("execprobe replacement and rejection pass.\n");
    return 0;
}
