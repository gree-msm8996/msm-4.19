/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Gree G0245D: carry the board device tree inside the kernel image.
 *
 * LK does not pass a usable FDT pointer when the kernel is hot booted, so the
 * blob travels with the image and setup_machine_fdt() falls back to it.
 * Placed in .rodata (not .init) because the raw blob is still reachable after
 * initmem is freed.
 */
	.section .rodata, "a"
	.balign 8
	.globl	__gree_dtb_start
__gree_dtb_start:
	.incbin	"arch/arm64/boot/dts/qcom/g0245d-msm8996-v3-pmi8996-mtp.dtb"
	.globl	__gree_dtb_end
__gree_dtb_end:
	.balign 8
