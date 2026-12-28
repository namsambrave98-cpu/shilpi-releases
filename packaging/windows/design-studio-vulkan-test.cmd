@echo off
rem Starts the installed Design Studio on Vulkan instead of Direct3D, for this one start only.
set AKRITI_GRAPHICS=vulkan
start "" "%LOCALAPPDATA%\Programs\Design Studio\bin\design-studio.exe"
