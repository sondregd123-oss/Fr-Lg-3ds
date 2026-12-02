@ Linked before the game's objects, as game_end.s is after them: between the two
@ lies every variable of the game, which a soft reset puts back as at start-up
@ (SoftReset in 3ds_game_bridge.c).
	.section .data.ctr_game_begin, "aw", %progbits
	.align 3
	.global __ctr_game_data
__ctr_game_data:
	.space 8

	.section .bss.ctr_game_begin, "aw", %nobits
	.align 3
	.global __ctr_game_bss
__ctr_game_bss:
	.space 8
