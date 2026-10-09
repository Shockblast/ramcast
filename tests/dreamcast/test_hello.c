/* test_hello.c — Minimal KOS boot check (no ramcast, no screen helper).
 *
 * Answers: does a plain ELF from this toolchain even start under
 * Dreamshell? If this freezes too, the problem is delivery/toolchain,
 * not ramcast. A return from main should drop back to Dreamshell.
 */
#include <stdio.h>

int main(void)
{
	printf("HELLO from ramcast toolchain\n");
	printf("If you read this on serial, boot works.\n");
	return 0;
}
