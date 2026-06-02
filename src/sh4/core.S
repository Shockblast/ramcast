/* 
 * SH-4 Store Queue Flush — non-inline version.
 * Calling this from C avoids GCC SH-4 backend literal pool
 * misplacement when inline asm (pref) appears inside loops.
 *
 * void ram_sq_flush_real(const void *addr)
 *
 * addr: destination address in PVR RAM or system RAM.
 */
.text
.global _ram_sq_flush_real
.type _ram_sq_flush_real, @function

_ram_sq_flush_real:
	/* r4 = addr (first arg in SH-4 calling convention)
	 * r0-r7 are scratch (caller-saved), so no need to preserve them.
	 */
	mov	r4, r0
	mov.l	sq_mask, r1
	and	r1, r0
	mov.l	sq_base, r2
	or	r2, r0
	pref	@r0
	/* 3 NOPs after PREF: SH-4 errata workaround.
	 * If an exception occurs within 3 instructions after PREF,
	 * the SQ store may execute out of order, corrupting the transfer. */
	nop
	nop
	nop
	rts
	nop

.align 4
sq_mask:
	.long	0x03ffffe0
sq_base:
	.long	0xe0000000
