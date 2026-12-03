/* PathCch*: which calls are compared (tools: pathtruth.c records the answers of a
 * real Windows 8 kernelbase.dll, pathcheck.c compares src/kernelvx/path.c) */
static const WCHAR *const PATHS[] = {
    L"", L"C:", L"C:\\", L"c:\\x", L"C:a", L"C:a\\b", L"C:\\a", L"C:\\a\\", L"C:\\a\\b\\..", L"C:\\a\\b\\..\\", L"C:\\a\\..", L"C:\\a\\..\\",
    L"C:\\a\\..\\..\\b", L"C:\\a\\b\\..\\..", L"C:\\a\\b\\..\\..\\..", L"C:\\..", L"C:\\..\\", L"C:\\.", L"C:\\.\\", L"C:\\a\\.\\b", L"C:\\a\\b\\.", L"C:\\a\\b\\.\\", L"C:\\a.", L"C:\\a. ",
    L"C:\\a..", L"C:\\a...", L"C:\\a..\\", L"C:\\a.\\", L"C:\\a \\b", L"C:\\a ", L"C:\\a.\\b", L"C:\\a..\\b", L"C:\\a\\\\b", L"C:\\\\a", L"C:\\a\\\\..\\b", L"C:\\a\\\\",
    L"a", L"a\\", L"a\\b", L"a\\b\\", L"a\\..", L"a\\..\\", L"a\\..\\b", L"a\\b\\..", L"a\\b\\..\\..", L"a\\..\\..", L"..", L"..\\", L"..\\a", L"..\\..\\a", L".", L".\\", L".\\a", L"a\\.", L"a.", L"a..", L"a.b.", L".a", L"..a", L"...", L"a\\...",
    L"\\", L"\\a", L"\\a\\", L"\\a\\..", L"\\a\\b\\..", L"\\..", L"\\..\\a", L"\\.", L"\\a\\..\\..",
    L"\\\\", L"\\\\\\", L"\\\\a", L"\\\\srv", L"\\\\srv\\", L"\\\\srv\\sh", L"\\\\srv\\sh\\", L"\\\\srv\\sh\\a", L"\\\\srv\\sh\\a\\", L"\\\\srv\\sh\\a\\b", L"\\\\srv\\sh\\a\\..", L"\\\\srv\\sh\\a\\b\\..", L"\\\\srv\\sh\\..", L"\\\\srv\\sh\\..\\..", L"\\\\srv\\..", L"\\\\srv\\..\\a", L"\\\\..", L"\\\\.", L"\\\\.\\dev", L"\\\\srv\\sh.", L"\\\\srv\\\\a", L"\\\\srv.x",
    L"\\\\?\\", L"\\\\?\\a", L"\\\\?\\C:", L"\\\\?\\C:\\", L"\\\\?\\C:\\a", L"\\\\?\\C:\\a\\", L"\\\\?\\C:\\a\\..", L"\\\\?\\C:\\a\\b\\..", L"\\\\?\\C:\\..", L"\\\\?\\c:a", L"\\\\?\\C:\\a.", L"\\\\?\\C:\\a.b",
    L"\\\\?\\UNC", L"\\\\?\\UNC\\", L"\\\\?\\UNC\\srv", L"\\\\?\\UNC\\srv\\", L"\\\\?\\UNC\\srv\\sh", L"\\\\?\\UNC\\srv\\sh\\", L"\\\\?\\UNC\\srv\\sh\\a", L"\\\\?\\UNC\\srv\\sh\\a\\..", L"\\\\?\\UNC\\srv\\sh\\..", L"\\\\?\\unc\\srv\\sh\\a",
    L"\\\\?\\Volume{e51a1864-6f2d-4019-b73d-f4e60e600c26}", L"\\\\?\\Volume{e51a1864-6f2d-4019-b73d-f4e60e600c26}\\", L"\\\\?\\Volume{e51a1864-6f2d-4019-b73d-f4e60e600c26}\\a\\b", L"\\\\?\\Volume{e51a1864-6f2d-4019-b73d-f4e60e600c26}\\a\\..", L"\\\\?\\volume{e51a1864-6f2d-4019-b73d-f4e60e600c26}\\..\\a", L"\\\\?\\Volume{zz}\\a",
    L"C:/a/b", L"C:/", L"/a/b", L"//srv/sh", L"C:\\a/b.c/d", L"C:\\a.b", L"C:\\a.b.c", L"C:\\a.b c", L"C:\\a b.c", L"C:\\a.b\\c", L"C:\\a. b", L"C:\\a..b", L"C:\\.a", L"C:\\...", L"C:\\a\\...\\b", L"C:\\ a", L"C:\\a\\ ..\\b", L"C:\\a\\.. \\b", L"1:\\a", L"CC:\\a", L":a", L"C:\\a:b", L"C:\\a*\\b?", L"a:b\\..", L"C:..", L"C:.", L"C:..\\a", L"C:a\\..", L"C:a\\..\\b", L"C:\\*.", L"C:\\*..", L"C:\\a*.", L"*.",
};
static const WCHAR *const MORE[] = { L"", L"x", L"x\\", L"..", L"..\\x", L"..\\..", L".", L".\\x", L"\\", L"\\x", L"\\..\\x", L"\\\\x", L"\\\\s\\h\\x", L"D:", L"D:\\", L"D:\\x", L"D:x", L"\\\\?\\D:\\x", L"\\\\?\\UNC\\s\\h\\x", L"x.", L"x ", L"a\\b" };
static const WCHAR *const EXTS[] = { L".q", L"q", L"", L".", L".q.r", L"q r", L".q\\r", L"..q", L" .q", L"q." };
static const ULONG FLAGS[] = { 0, 1 };
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
