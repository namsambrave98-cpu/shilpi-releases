@echo off
rem Starts the installed Shilpi on Vulkan instead of Direct3D, for this one start only.
set AKRITI_GRAPHICS=vulkan
start "" "%LOCALAPPDATA%\Programs\Shilpi\bin\shilpi.exe"
