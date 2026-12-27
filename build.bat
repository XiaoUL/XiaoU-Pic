@echo off
rem Build XiaoUPic.exe with MSYS2 MinGW-w64 GCC.
rem The PATH line is required: cc1plus needs the mingw DLLs, otherwise g++ exits 1 with no output.
setlocal
cd /d "%~dp0"
set "PATH=C:\msys64\mingw64\bin;C:\msys64\usr\bin;%PATH%"

where g++ >nul 2>&1
if errorlevel 1 (
    echo [ERROR] g++ not found. Install MSYS2 and run:
    echo         pacman -S --noconfirm mingw-w64-x86_64-gcc
    pause
    exit /b 1
)

echo [1/1] Compiling XiaoUPic.exe ...
g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -municode -mwindows -static -o XiaoUPic.exe ^
    main.cpp imgio.cpp assoc.cpp update.cpp ^
    -lgdiplus -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -lshlwapi -ldwmapi -lwindowscodecs -lwinhttp
if errorlevel 1 (
    echo [ERROR] build failed
    pause
    exit /b 1
)

echo.
echo === Done ===
echo   XiaoUPic.exe
pause
