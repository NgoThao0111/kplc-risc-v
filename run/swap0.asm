.data
X:  .word 0
Y:  .word 0
.text
main:
    mv fp, sp
    li a7, 5
    ecall
    la t0, X
    sw a0, 0(t0)
    li a7, 5
    ecall
    la t0, Y
    sw a0, 0(t0)
    la a0, X
    la a1, Y
    jal SWAP
    la t0, X
    lw a0, 0(t0)
    li a7, 1
    ecall
    li a0, 10
    li a7, 11
    ecall
    la t0, Y
    lw a0, 0(t0)
    li a7, 1
    ecall
    li a0, 10
    li a7, 11
    ecall
    li a7, 10
    ecall

SWAP:
    addi sp, sp, -32
    sw ra, 28(sp)
    sw fp, 24(sp)
    addi fp, sp, 32
    sw a0, -12(fp)
    sw a1, -16(fp)
    lw t0, -12(fp)
    lw t0, 0(t0)
    sw t0, -20(fp)
    lw t0, -16(fp)
    lw t0, 0(t0)
    lw t1, -12(fp)
    sw t0, 0(t1)
    lw t0, -20(fp)
    lw t1, -16(fp)
    sw t0, 0(t1)
    lw ra, -4(fp)
    mv sp, fp
    lw fp, -8(fp)
    ret
