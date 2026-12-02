# Adapted from the Lab 4 register probe.
.text
.globl lab5_probe_switch
.type lab5_probe_switch, @function
lab5_probe_switch:
    addi sp, sp, -112
    sd ra, 0(sp)
    sd s0, 8(sp)
    sd s1, 16(sp)
    sd s2, 24(sp)
    sd s3, 32(sp)
    sd s4, 40(sp)
    sd s5, 48(sp)
    sd s6, 56(sp)
    sd s7, 64(sp)
    sd s8, 72(sp)
    sd s9, 80(sp)
    sd s10, 88(sp)
    sd s11, 96(sp)
    sd sp, 104(sp)
    li s0, 1000
    li s1, 1001
    li s2, 1002
    li s3, 1003
    li s4, 1004
    li s5, 1005
    li s6, 1006
    li s7, 1007
    li s8, 1008
    li s9, 1009
    li s10, 1010
    li s11, 1011
    call schedule
    li a0, 1
    ld t0, 104(sp)
    bne sp, t0, 1f
    li t0, 1000
    bne s0, t0, 1f
    li t0, 1001
    bne s1, t0, 1f
    li t0, 1002
    bne s2, t0, 1f
    li t0, 1003
    bne s3, t0, 1f
    li t0, 1004
    bne s4, t0, 1f
    li t0, 1005
    bne s5, t0, 1f
    li t0, 1006
    bne s6, t0, 1f
    li t0, 1007
    bne s7, t0, 1f
    li t0, 1008
    bne s8, t0, 1f
    li t0, 1009
    bne s9, t0, 1f
    li t0, 1010
    bne s10, t0, 1f
    li t0, 1011
    bne s11, t0, 1f
    li a0, 0
1:  ld ra, 0(sp)
    ld s0, 8(sp)
    ld s1, 16(sp)
    ld s2, 24(sp)
    ld s3, 32(sp)
    ld s4, 40(sp)
    ld s5, 48(sp)
    ld s6, 56(sp)
    ld s7, 64(sp)
    ld s8, 72(sp)
    ld s9, 80(sp)
    ld s10, 88(sp)
    ld s11, 96(sp)
    addi sp, sp, 112
    ret
.size lab5_probe_switch, .-lab5_probe_switch
