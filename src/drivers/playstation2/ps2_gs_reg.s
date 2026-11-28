.set noreorder
.set noat
.set mips3

.global ps2_gs_poke64
ps2_gs_poke64:
    dsll32  $t0, $a1, 0
    dsrl32  $t0, $t0, 0     /* $t0 = zero-extended lo   */
    dsll32  $t1, $a2, 0     /* $t1 = hi << 32           */
    daddu   $t0, $t0, $t1
    sd      $t0, 0($a0)
    jr      $ra
    nop

.global ps2_gs_peek64
ps2_gs_peek64:
    ld      $v0, 0($a0)
    dsrl    $v1, $v0, 32
    jr      $ra
    nop
