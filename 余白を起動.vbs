Option Explicit

Dim files, shell, executable
Set files = CreateObject("Scripting.FileSystemObject")
Set shell = CreateObject("WScript.Shell")
shell.CurrentDirectory = files.GetParentFolderName(WScript.ScriptFullName)
executable = files.BuildPath(shell.CurrentDirectory, "build\windows\Yohaku.exe")
If Not files.FileExists(executable) Then
    MsgBox "build\windows\Yohaku.exe was not found.", vbExclamation, "YOHAKU"
    WScript.Quit 1
End If
shell.Run Chr(34) & executable & Chr(34) & " -windowed -ForceRes -ResX=1600 -ResY=1000", 1, False
