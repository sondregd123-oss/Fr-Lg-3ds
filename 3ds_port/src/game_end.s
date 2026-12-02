@ See game_begin.s.
	.section .data.ctr_game_end, "aw", %progbits
	.align 3
	.global __ctr_game_data_end
__ctr_game_data_end:
	.space 8

	.section .bss.ctr_game_end, "aw", %nobits
	.align 3
	.global __ctr_game_bss_end
__ctr_game_bss_end:
	.space 8
