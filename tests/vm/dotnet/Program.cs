// dntest <what>: exceptions in a .NET program, one way at a time. Exit code 0 and "ok <what>": as it has to be.
// Built for several .NET versions, with the runtime beside it: see dotnet.cmd.
using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Threading;
static class Bad { public static int X; static Bad() { throw new InvalidOperationException("in a type initializer"); } }
static class Worse { public static int X; static Worse() { X = Bad.X; } }
[ComImport, Guid("56fdf344-fd6d-11d0-958a-006097c9a090")] class TaskbarList { }
[ComImport, Guid("c43dc798-95d1-4bea-9030-bb99e2983a1a"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface ITaskbarList4
{
    void HrInit(); void AddTab(nint w); void DeleteTab(nint w); void ActivateTab(nint w); void SetActiveAlt(nint w);
    void MarkFullscreenWindow(nint w, int full); [PreserveSig] int SetProgressValue(nint w, ulong done, ulong all); [PreserveSig] int SetProgressState(nint w, int state);
}
static unsafe class P
{
    [DllImport("user32.dll")] static extern int EnumWindows(delegate* unmanaged[Stdcall]<nint, nint, int> f, nint p);
    [DllImport("kernel32.dll", SetLastError = true)] static extern int GetTickCount();
    static int s_seen;
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvStdcall) })]
    static int Each(nint w, nint p) { try { Deep(6); } catch (FormatException) { s_seen++; } return s_seen < 3 ? 1 : 0; }
    [MethodImpl(MethodImplOptions.NoInlining)]
    static int Deep(int n) { byte* b = stackalloc byte[40 + n]; b[n] = 1; if (n == 0) throw new FormatException("deep"); try { return Deep(n - 1) + b[n]; } finally { s_fin++; } }
    static int s_fin;
    static void Check(bool ok) { if (!ok) throw new Exception("not as it has to be"); }
    static void Test(string what)
    {
        switch (what)
        {
            case "throw": try { Deep(3); Check(false); } catch (FormatException e) { Check(e.StackTrace.Contains("Deep") && s_fin == 3); } break;
            case "again": for (int i = 0; i < 200; i++) try { try { Deep(3); } catch (FormatException) { throw; } } catch (Exception e) { Check(e is FormatException); } break;
            case "nested": try { try { Deep(2); } catch (FormatException) { try { Deep(4); } catch (FormatException) { } throw new ArgumentException("x"); } } catch (ArgumentException) { } break;
            case "null": try { string s = null; Check(s.Length == 1); } catch (NullReferenceException) { } break;
            case "taskbar": { var t = new Thread(() => { var l = (ITaskbarList4)new TaskbarList(); l.HrInit(); s_seen = 7; }); t.SetApartmentState(ApartmentState.STA); t.Start(); t.Join(); Check(s_seen == 7); break; }
            case "divide": try { int z = s_seen; Check(1 / z == 5); } catch (DivideByZeroException) { } break;
            case "cctor": try { Check(Worse.X == 5); } catch (TypeInitializationException e) { Check(e.InnerException is TypeInitializationException && e.InnerException.InnerException is InvalidOperationException); } break;
            case "native": EnumWindows(&Each, 0); Check(s_seen == 3); break;
            case "nodll": try { NativeLibrary.Load("no such library.dll"); Check(false); } catch (DllNotFoundException) { } break;
            case "reflect": try { typeof(P).GetMethod("Deep", (System.Reflection.BindingFlags)(-1)).Invoke(null, new object[] { 2 }); Check(false); } catch (System.Reflection.TargetInvocationException e) { Check(e.InnerException is FormatException); } break;
            case "filter": try { try { Deep(2); } catch (FormatException) when (Fails()) { Check(false); } } catch (FormatException) { } break;
            case "thread": { Exception got = null; var t = new Thread(() => { try { Deep(3); } catch (Exception e) { got = e; } }); t.Start(); t.Join(); Check(got is FormatException); break; }
            case "unhandled": AppDomain.CurrentDomain.UnhandledException += (s, a) => { try { Check(Bad.X == 5); } catch (TypeInitializationException) { Console.WriteLine("ok unhandled"); Console.Out.Flush(); Environment.Exit(0); } }; Deep(3); break;
            default: Console.WriteLine("?"); Environment.Exit(3); break;
        }
    }
    static bool Fails() { throw new Exception("in a filter"); }
    static int Main(string[] a)
    {
        foreach (var w in a) { Test(w); Console.WriteLine("ok " + w); }
        return 0;
    }
}
