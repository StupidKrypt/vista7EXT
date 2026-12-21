/* Calls every PathCch* function of path.c with the cases in cases.h and prints
 * the answers, one per line, for compare.py (see run.sh). */
#include "../../src/kernelvx/path.c"
#include "cases.h"
#include "run.h"
#include "out.h"
static const struct { const char *n; void *f; } V[] = {
    { "PathAllocCanonicalize", vx_PathAllocCanonicalize },
    { "PathAllocCombine", vx_PathAllocCombine },
    { "PathCchAddBackslash", vx_PathCchAddBackslash },
    { "PathCchAddBackslashEx", vx_PathCchAddBackslashEx },
    { "PathCchAddExtension", vx_PathCchAddExtension },
    { "PathCchAppend", vx_PathCchAppend },
    { "PathCchAppendEx", vx_PathCchAppendEx },
    { "PathCchCanonicalize", vx_PathCchCanonicalize },
    { "PathCchCanonicalizeEx", vx_PathCchCanonicalizeEx },
    { "PathCchCombine", vx_PathCchCombine },
    { "PathCchCombineEx", vx_PathCchCombineEx },
    { "PathCchFindExtension", vx_PathCchFindExtension },
    { "PathCchIsRoot", vx_PathCchIsRoot },
    { "PathCchRemoveBackslash", vx_PathCchRemoveBackslash },
    { "PathCchRemoveBackslashEx", vx_PathCchRemoveBackslashEx },
    { "PathCchRemoveExtension", vx_PathCchRemoveExtension },
    { "PathCchRemoveFileSpec", vx_PathCchRemoveFileSpec },
    { "PathCchRenameExtension", vx_PathCchRenameExtension },
    { "PathCchSkipRoot", vx_PathCchSkipRoot },
    { "PathCchStripPrefix", vx_PathCchStripPrefix },
    { "PathCchStripToRoot", vx_PathCchStripToRoot },
    { "PathIsUNCEx", vx_PathIsUNCEx },
};
static FARPROC get(const char *n) { unsigned i; for (i = 0; i < COUNT(V); i++) if (!lstrcmpA(V[i].n, n)) return (FARPROC)V[i].f; put("missing ", 8); put(0, 0); ExitProcess(2); return 0; }
void start(void) { run_all(); put(0, 0); ExitProcess(0); }
