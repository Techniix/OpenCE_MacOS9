/*
APPLICATION.H

What a Mac program has around its window (application.c): menus, the About
box, and the Finder's requests.
*/

#ifndef MACOS9_APPLICATION_H
#define MACOS9_APPLICATION_H

/* the menu bar, and the Finder's request to quit: before the first event */
void macos9_application_start(void);
/* what MenuSelect or MenuKey returned */
void macos9_menu_choose(long choice);
/* a high-level event */
void macos9_apple_event(void *event);

/* port/retro_sdl/src/macos9.c's: as if the window's close box was clicked */
void macos9_quit_ask(void);

/* this one's version: "0.3b2" */
const char *macos9_version(void);

#endif
