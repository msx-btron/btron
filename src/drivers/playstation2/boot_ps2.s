.set noreorder
.set noat

.global _start
.global ps2_delay_cycles
.global ps2_halt

.extern ps2_kernel_main
.extern __bss_start
.extern _end
.extern _gp

#define PS2_STACK_TOP       0x01FF0000

.section .text.startup, "ax", @progbits
.align 4

_start:

    la      $gp, _gp
    lui     $sp, 0x01FF
    move    $fp, $sp

    la      $t0, __bss_start
    la      $t1, _end
    beq     $t0, $t1, 2f
    nop

1:
    sw      $zero, 0($t0)
    addiu   $t0, $t0, 4
    sltu    $t2, $t0, $t1
    bnez    $t2, 1b
    nop

2:

    jal     ps2_kernel_main
    nop

ps2_halt:
3:
    .set push
    .set mips3                /* wait is not a mips2 mnemonic; the CPU is a R5900 */
    wait
    .set pop
    b       3b
    nop

ps2_delay_cycles:
4:
    bgtz    $a0, 4b
    subu    $a0, $a0, 1
    jr      $ra
    nop

.global ps2_count_read
ps2_count_read:
    mfc0    $v0, $9, 0
    jr      $ra
    nop

.global ps2_set_gs_crt
ps2_set_gs_crt:
    li      $v1, 0x02           /* SetGsCrt syscall */
    syscall
    jr      $ra
    nop

.global ps2_gs_put_imr
ps2_gs_put_imr:
    li      $v1, 0x71           /* GsPutIMR syscall */
    syscall
    jr      $ra
    nop

    .set push
    .set noreorder
    .globl  ps2_ee_syscall3
    .type   ps2_ee_syscall3, @function
ps2_ee_syscall3:
    move    $v1, $a0            /* the syscall number is not an argument */
    move    $a0, $a1
    move    $a1, $a2
    move    $a2, $a3
    syscall
    jr      $ra
    nop
    .set pop

    .set push
    .set mips3
    .set noreorder
    .globl  ps2_ee_enable_interrupts
    .type   ps2_ee_enable_interrupts, @function
ps2_ee_enable_interrupts:
    sync                        /* commit what is already in the store buffer */
    mfc0    $v0, $12            /* CP0.Status */
    li      $v1, 0x10000
    or      $v0, $v0, $v1
    mtc0    $v0, $12
    sync                        /* let the new Status take effect */
    jr      $ra
    nop

    .globl  ps2_ee_exit_handler
    .type   ps2_ee_exit_handler, @function
ps2_ee_exit_handler:
    sync
    mfc0    $v0, $12
    li      $v1, 0x10000
    or      $v0, $v0, $v1
    mtc0    $v0, $12
    sync
    jr      $ra
    nop
    .set pop

    .set push
    .set noreorder
    .globl  btron_ctx_switch
    .type   btron_ctx_switch, @function
btron_ctx_switch:
    addiu   $sp, $sp, -48
    sw      $s0,  0($sp)
    sw      $s1,  4($sp)
    sw      $s2,  8($sp)
    sw      $s3, 12($sp)
    sw      $s4, 16($sp)
    sw      $s5, 20($sp)
    sw      $s6, 24($sp)
    sw      $s7, 28($sp)
    sw      $fp, 32($sp)
    sw      $gp, 36($sp)
    sw      $ra, 40($sp)
    sw      $sp,  0($a0)
    move    $sp, $a1
    lw      $s0,  0($sp)
    lw      $s1,  4($sp)
    lw      $s2,  8($sp)
    lw      $s3, 12($sp)
    lw      $s4, 16($sp)
    lw      $s5, 20($sp)
    lw      $s6, 24($sp)
    lw      $s7, 28($sp)
    lw      $fp, 32($sp)
    lw      $gp, 36($sp)
    lw      $ra, 40($sp)
    addiu   $sp, $sp, 48
    jr      $ra
    nop
    .set pop
