/* fontalias.h - map Windows 10/11 system UI and icon font families to fonts
 * installed on Vista, 7 and 8 when the requested family is missing.
 * Included by dwrvx.c and gdivx.c. */
#ifndef VX_FONTALIAS_H
#define VX_FONTALIAS_H
#include "vx.h"

typedef struct {
    const WCHAR *want;
    const WCHAR *fallback1;
    const WCHAR *fallback2;
} vx_font_alias_entry;

static const vx_font_alias_entry g_vx_font_aliases[] = {
    { L"Segoe UI Variable",         L"Segoe UI",        L"Arial" },
    { L"Segoe UI Variable Text",    L"Segoe UI",        L"Arial" },
    { L"Segoe UI Variable Display", L"Segoe UI",        L"Arial" },
    { L"Segoe UI Variable Small",   L"Segoe UI",        L"Arial" },
    { L"Segoe Fluent Icons",        L"Segoe UI Symbol", L"Segoe UI" },
    { L"Segoe MDL2 Assets",         L"Segoe UI Symbol", L"Segoe UI" },
    { L"Segoe UI Emoji",            L"Segoe UI Symbol", L"Segoe UI" },
    { L"Segoe UI Symbol",           L"Lucida Sans Unicode", L"Segoe UI" },
    { L"Segoe UI Historic",         L"Segoe UI",        L"Arial" },
    { L"Segoe UI Semilight",        L"Segoe UI",        L"Arial" },
    { L"Segoe UI Semibold",         L"Segoe UI",        L"Arial" },
    { L"Segoe UI Light",            L"Segoe UI",        L"Arial" },
    { L"Segoe UI Black",            L"Segoe UI",        L"Arial" },
    { L"Aptos",                     L"Calibri",         L"Segoe UI" },
    { L"Aptos Display",             L"Calibri",         L"Segoe UI" },
    { L"Aptos Narrow",              L"Calibri",         L"Segoe UI" },
    { L"Aptos Mono",                L"Consolas",        L"Courier New" },
    { L"Cascadia Code",             L"Consolas",        L"Courier New" },
    { L"Cascadia Mono",             L"Consolas",        L"Courier New" },
    { L"Bahnschrift",               L"Segoe UI",        L"Arial" },
    { L"HoloLens MDL2 Assets",      L"Segoe UI Symbol", L"Segoe UI" },
    { L"Yu Gothic",                 L"Meiryo",          L"MS Gothic" },
    { L"Yu Gothic UI",              L"Meiryo UI",       L"Meiryo" },
    { L"Microsoft YaHei UI",        L"Microsoft YaHei", L"SimSun" },
    { L"Microsoft JhengHei UI",     L"Microsoft JhengHei", L"PMingLiU" },
    { L"Malgun Gothic",             L"Gulim",           L"Dotum" },
    { L"Sitka Text",                L"Georgia",         L"Times New Roman" },
    { L"Sitka Display",             L"Georgia",         L"Times New Roman" },
    { L"Sitka Subheading",          L"Georgia",         L"Times New Roman" },
    { L"Sitka Heading",             L"Georgia",         L"Times New Roman" },
    { L"Sitka Small",               L"Georgia",         L"Times New Roman" },
    { L"Sitka Banner",              L"Georgia",         L"Times New Roman" },
    { L"Nirmala UI",                L"Segoe UI",        L"Arial" },
};

static const vx_font_alias_entry *vx_find_font_alias(const WCHAR *name)
{
    UINT i;
    if (!name || !*name || vx_shim_off(VX_SHIM_NO_FONTALIAS)) return NULL;
    for (i = 0; i < sizeof(g_vx_font_aliases) / sizeof(g_vx_font_aliases[0]); i++)
        if (!vx_wcsicmp(name, g_vx_font_aliases[i].want)) return &g_vx_font_aliases[i];
    return NULL;
}

#endif
