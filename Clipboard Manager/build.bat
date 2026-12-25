@echo off
windres app.rc -O coff -o app.res || goto :e
g++ main.cpp app.res -o "Clipboard Manager.exe" -std=c++17 -D_WIN32_WINNT=0x0601 -Os -s -fno-asynchronous-unwind-tables -fno-ident -ffunction-sections -fdata-sections "-Wl,--gc-sections" -static -mwindows -municode -fno-exceptions -fno-rtti -lgdiplus -lshlwapi -lshell32 -lole32 -ladvapi32 -lcomctl32 -lcomdlg32
if errorlevel 1 goto :e
echo Build OK
pause
exit /b
:e
echo Build FAILED
pause
