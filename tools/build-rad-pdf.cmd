@echo off
REM ZX-02: builds rad-pdf.exe (tools/rad_pdf.cpp) statically against a PDFium build, no pdfium DLL.
REM   build-rad-pdf.cmd <pdfium checkout> <out dir>
REM PDFium: https://pdfium.googlesource.com/pdfium, branch chromium/8209, f49e2ed65c859c50a4c1959b7c57c5b6dec1ab40,
REM gn args (out\rel\args.gn): is_debug=false is_component_build=false pdf_is_standalone=true
REM   pdf_is_complete_lib=true pdf_enable_v8=false pdf_enable_xfa=false pdf_use_partition_alloc=false
REM   use_custom_libcxx=false clang_use_chrome_plugins=false treat_warnings_as_errors=false symbol_level=0
REM   target_cpu="x64"; build target `pdfium` -> out\rel\obj\pdfium.lib (static CRT, MSVC STL).
setlocal
set "PDFIUM=%~1"
set "OUT=%~2"
if "%PDFIUM%"=="" exit /b 2
if "%OUT%"=="" exit /b 2
if not exist "%PDFIUM%\out\rel\obj\pdfium.lib" (echo no %PDFIUM%\out\rel\obj\pdfium.lib & exit /b 1)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist "%OUT%" mkdir "%OUT%"
rem /Brepro: no timestamps, so the same inputs give the same bytes (ZX-02 checks two builds).
cl /nologo /O2 /MT /EHsc /std:c++17 /W3 /DNOMINMAX /guard:cf /Qspectre- /Brepro ^
   /I"%PDFIUM%\public" "%~dp0rad_pdf.cpp" /Fo"%OUT%\rad_pdf.obj" /Fe"%OUT%\rad-pdf.exe" ^
   /link /Brepro /GUARD:CF /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /CETCOMPAT ^
   "%PDFIUM%\out\rel\obj\pdfium.lib" user32.lib gdi32.lib advapi32.lib winmm.lib dbghelp.lib ^
   ole32.lib shell32.lib ws2_32.lib || exit /b 1
rem The server starts the reader with a token restricted to RESTRICTED (S-1-5-12), which may read
rem and run only what grants it: grant it on the reader, and on nothing else.
icacls "%OUT%\rad-pdf.exe" /grant *S-1-5-12:(RX) >nul || exit /b 1
endlocal
