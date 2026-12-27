/* private.h - texts and files without what is private in them (secrets.h says what). */
#ifndef VX_PRIVATE_H
#define VX_PRIVATE_H
#include <windows.h>
/* in place, with the names of this PC and its users */
void vx_private(WCHAR *t);
/* for a program that runs for days: also those who have come since */
void vx_private_again(void);
/* a copy without them (HeapFree); NULL: no memory */
WCHAR *vx_private_copy(const WCHAR *t);
/* a text file (UTF-8, UTF-16 or the PC's code page), up to 16 MB: 1 changed, 0 nothing in it or not a text, -1 failed.
 * Its time stays. A link is not followed. */
int vx_private_file(const WCHAR *path);
/* every text (.txt .log .csv .old .json .xml .ini .reg .wer .nfo) in a folder and the ones in it: how many were changed; *failed: not done */
int vx_private_folder(const WCHAR *dir, int *failed);
#endif
