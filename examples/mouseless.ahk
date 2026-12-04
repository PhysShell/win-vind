#Requires AutoHotkey v2.0

; Point this at your portable win-vind.exe when the files are in different directories.
WinVindExe := A_ScriptDir "\win-vind.exe"

^!F6::WinVind("easyclick_left")
^!F7::WinVind("hint_window")

WinVind(command) {
    global WinVindExe
    Run Format('"{1}" --func {2}', WinVindExe, command)
}
