@echo off
where gcc >nul 2>nul
if errorlevel 1 (
    echo gcc not found. Install it once with:
    echo   winget install BrechtSanders.WinLibs.POSIX.UCRT
    exit /b 1
)
gcc -std=c99 -O2 -Wall -Wextra src\lexer.c src\parser.c src\main.c src\gen_c.c src\runtime_emit.c src\diag.c src\ast.c src\gen_js.c -o mg.exe
if errorlevel 1 exit /b 1
echo Built mg.exe
