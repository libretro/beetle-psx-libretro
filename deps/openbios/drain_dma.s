/* Patch applied to the upstream openbios.bin (see README.md).
 *
 * After the shell returns, the boot sequence calls initCDRom, which
 * writes DPCR = 9099h and with it disables the GPU DMA channel. The
 * shell can return with its last GPU list still in flight; disabled,
 * that transfer stays pending and the first GPU_cw a game makes waits
 * on it until its timeout. The call to initCDRom at BFC07F04h is
 * pointed at this stub, placed in the image's zero padding at
 * BFC60000h: it waits, bounded like GPU_sync, for the channel to go
 * idle, then continues into initCDRom. The same fix in the source
 * (shell/shell.c, startShell: GPU_sync() after the shell returns) is
 * sent upstream.
 *
 *   mipsel-linux-gnu-as -march=mips1 -EL -o drain_dma.o drain_dma.s
 *   mipsel-linux-gnu-ld -Ttext=0xbfc60000 -EL -e drain -o drain_dma.elf drain_dma.o
 *   mipsel-linux-gnu-objcopy -O binary -j .text drain_dma.elf drain_dma.bin */
        .set noreorder
        .set noat
        .text
        .globl drain
drain:
        lui     $t0, 0x1f80
        lui     $t1, 0x0100             /* CHCR busy */
        lui     $t2, 0x0010             /* turns before giving up */
1:      lw      $t3, 0x10a8($t0)        /* DMA2 CHCR */
        addiu   $t2, $t2, -1
        and     $t3, $t3, $t1
        beqz    $t3, 2f
        nop
        bnez    $t2, 1b
        nop
2:      j       0xbfc03168              /* initCDRom */
        nop
