#ifndef GUARD_3DS_FAULT_H
#define GUARD_3DS_FAULT_H

/* Reads and writes near address 0, as harmless as on the GBA (3ds_fault.c). */

#include <stdbool.h>
#include <stdint.h>

/* Faults below this address are the game's; the GBA has its BIOS there. */
#define FAULT_LIMIT 0x4000

/* For the game's thread, once. */
void Fault_Init(void);
/* How many accesses were skipped, and the address of the last one's code. */
uint32_t Fault_Count(uint32_t *lastPc);

/* If `instruction` (ARM state) is a load or store of the address `far` with the
 * registers r (r0-r15, r15 being its own address): makes its loads 0, does its
 * writeback, moves r15 past it and returns true. Else changes nothing. */
bool Fault_Skip(uint32_t instruction, uint32_t *r, uint32_t cpsr, uint32_t far);

#endif
