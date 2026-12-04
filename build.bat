@echo off
rem IFIT DebugTools 构建脚本（Windows / MinGW-w64）
rem
rem   build.bat          只编译 GUI（使用 generated\ 中已生成的 blob 头）
rem   build.bat agents   先重新编译 agents\ 里的组件，再重新生成 blob 并编译 GUI
rem
rem 依赖：
rem   i686-w64-mingw32-gcc     必须（MSYS2: mingw-w64-i686-gcc）
rem   x86_64-w64-mingw32-gcc   可选，用于 64 位注入器/Agent
rem   python                   可选，用于重新生成 blob；没有则用现有 generated\*.h
rem   JDK 8                    仅在重新编译 push3012 时需要，路径用 JDK8 或 JAVA_HOME 指定
rem
rem 可用环境变量覆盖：CC、CC64、JDK8

setlocal
cd /d "%~dp0"

if "%CC%"=="" set "CC=i686-w64-mingw32-gcc"
if "%CC64%"=="" set "CC=x86_64-w64-mingw32-gcc"

where %CC% >nul 2>nul
if errorlevel 1 (
    echo [!] 找不到 %CC%，请先安装 MinGW-w64 32 位编译器
    exit /b 1
)

if /i "%~1"=="agents" (
    call :build_agents
    if errorlevel 1 exit /b 1
)

rem ---- 生成 blob 头文件 ----
where python >nul 2>nul
if not errorlevel 1 (
    python tools\gen_blobs.py
    if errorlevel 1 (
        echo [!] blob 生成失败
        exit /b 1
    )
) else (
    echo [!] 未找到 python，使用 generated\ 中现有的 blob 头文件
)

rem ---- 编译 GUI ----
echo [*] 编译 GUI ...
%CC% -O2 -Wall -mwindows -Iinclude -Igenerated ^
    -o IFIT_DebugTools.exe ^
    src\win_gui.c src\util.c src\net.c src\shell.c src\server.c ^
    src\local.c src\ui.c ^
    -lws2_32 -lgdi32 -luser32 -lole32 -lshell32 -liphlpapi ^
    -lcomdlg32 -lcomctl32
if errorlevel 1 (
    echo [!] 编译失败
    exit /b 1
)

echo [+] 完成：%CD%\IFIT_DebugTools.exe
exit /b 0


:build_agents
echo [*] 编译 agents（32 位）...
%CC% -O2 -Wall -o agents\inject.exe src\inject.c
if errorlevel 1 exit /b 1

%CC% -O2 -Wall -DLHOST=\"127.0.0.1\" -DLPORT=4444 ^
    -o agents\loader32.exe src\win_loader.c -lws2_32
if errorlevel 1 exit /b 1

%CC% -O2 -Wall -shared -o agents\nofullscreen.dll src\nofullscreen.c -luser32
if errorlevel 1 exit /b 1

set "JDK=%JDK8%"
if "%JDK%"=="" set "JDK=%JAVA_HOME%"
if exist "%JDK%\include\jni.h" (
    echo [*] 使用 JDK 头文件：%JDK%
    %CC% -O2 -Wall -shared -o agents\push3012.dll src\push3012.c ^
        -Iinclude -I"%JDK%\include" -lws2_32
    if errorlevel 1 exit /b 1
) else (
    echo [!] 未找到 JDK 8 头文件，保留现有 agents\push3012.dll
)

where %CC64% >nul 2>nul
if errorlevel 1 (
    echo [!] 没有 %CC64%，保留现有 64 位组件
    exit /b 0
)

echo [*] 编译 64 位组件 ...
%CC64% -O2 -Wall -o agents\inject64.exe src\inject.c
if errorlevel 1 exit /b 1

if exist "%JDK%\include\jni.h" (
    %CC64% -O2 -Wall -shared -o agents\push3012_64.dll src\push3012.c ^
        -Iinclude -I"%JDK%\include" -lws2_32
    if errorlevel 1 exit /b 1
)
exit /b 0
