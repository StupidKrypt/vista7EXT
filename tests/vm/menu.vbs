' menu.vbs <file or folder> [entry to choose]
' The entries of VistaExt in a file's right-click menu, as Explorer has them
' (Shell.Application's FolderItem.Verbs): prints them; the exit code is their
' number. With a second argument, the entry of that name is then chosen.
Option Explicit
Dim fso, p, item, v, n, t
Set fso = CreateObject("Scripting.FileSystemObject")
p = fso.GetAbsolutePathName(WScript.Arguments(0))
Set item = CreateObject("Shell.Application").Namespace(fso.GetParentFolderName(p)).ParseName(fso.GetFileName(p))
If item Is Nothing Then WScript.Echo "not found: " & p : WScript.Quit 99
n = 0
For Each v In item.Verbs
    t = Replace(v.Name, "&", "")
    If InStr(1, t, "VistaExt", 1) > 0 Then
        n = n + 1
        WScript.Echo "  entry: " & t
    End If
Next
If WScript.Arguments.Count > 1 Then
    For Each v In item.Verbs
        If LCase(Replace(v.Name, "&", "")) = LCase(WScript.Arguments(1)) Then v.DoIt : WScript.Sleep 4000 : Exit For
    Next
End If
WScript.Quit n
