	.section .data.ps2_sys_vol, "aw", @progbits
	.balign 1024

	.globl	ps2_sys_vol_image
ps2_sys_vol_image:
	.incbin	".build/ps2_sys.vol"

	.globl	ps2_sys_vol_image_end
ps2_sys_vol_image_end:
