/* tree.h - DirectComposition's device, targets and visuals where Windows has none (tree.c) */
#ifndef VX_DCOMP_TREE_H
#define VX_DCOMP_TREE_H
#include <objbase.h>
/* DCompositionCreateDevice; <iid> is IUnknown or IDCompositionDevice */
HRESULT tree_device(IUnknown *rendering, REFIID iid, void **out);
#endif
