/*
MSVC_GCC.C

What MSVC's compiler has built in and the game calls, for gcc.
*/

/* scenario.c: only keeps the compiler from moving loads across it */
void _ReadWriteBarrier(void)
{
	__asm__ __volatile__("" : : : "memory");
}
