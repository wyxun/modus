@echo off
rem Use native GNU Make on Windows. No automatic flashing or RTT sessions.
mingw32-make.exe %*
exit /b %ERRORLEVEL%
