/*
START.C

The program's start: what has to be there before the game's main
(source/shell/shell_xbox.c, compiled as halo_main), in the order it is needed.
*/

int halo_main(void);
void macos9_window_reserve(void);
void macos9_system_start(void);

int main(void)
{
#ifdef macintosh
	macos9_system_start();
#endif
	macos9_window_reserve();
	return halo_main();
}
