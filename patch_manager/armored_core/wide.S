#include "addresses.h"

   .set noreorder
   .set noat
   .section .text.entry,"ax",@progbits
   .globl display_origin_hook
   .ent display_origin_hook
display_origin_hook:
   /* PutDispEnv's caller and target of the displaced jalr. */
   lw      $a1, 0x20($sp)
   addiu   $sp, $sp, -32
   sw      $ra, 28($sp)
   sw      $v0, 24($sp)
   jal     record_display_origin
    sw     $a0, 20($sp)
   lw      $t9, 24($sp)
   lw      $a0, 20($sp)
   lw      $ra, 28($sp)
   jr      $t9
    addiu  $sp, $sp, 32
   .end display_origin_hook

   /* Mark the first call after camera setup. Preserve all the original
    * arguments (including the fifth on the caller's stack) and link. */
   .macro view name, target
   .globl begin_\name
begin_\name:
   lui     $v0, %hi(AC_WIDE_STATE)
   j       \target
    sw     $sp, %lo(AC_WIDE_STATE)($v0)
   .endm

   view single, 0x80013f5c
   view split,  0x8006d65c
