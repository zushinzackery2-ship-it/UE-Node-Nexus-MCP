@echo off
setlocal
call "%~dp0vs_env.bat"
if errorlevel 1 exit /b 1
set "MRQ_OBJECTS=%~dp0..\..\build\validation\Plugins\UeNodeNexusBridge\Intermediate\Build\Win64\x64\UnrealEditor\Development\UeNodeNexusBridge"
if not defined UE_NEXUS_ENGINE_DIR exit /b 2
pushd "%UE_NEXUS_ENGINE_DIR%\Engine\Source"
rem UBT generates the exact non-unity include/define/PCH contract. Compile the
rem changed domain against those response files without rebuilding every domain.
for %%N in (NexusMovieRenderExecution NexusMovieRenderJob NexusMovieRenderQueue NexusMovieRenderRead NexusMovieRenderReceipt NexusMovieRenderService NexusMovieRenderSettings NexusMovieRenderFixtureTests) do (
    if not exist "%MRQ_OBJECTS%\%%N.cpp.obj.rsp" exit /b 2
    cl.exe @"%MRQ_OBJECTS%\%%N.cpp.obj.rsp"
    if errorlevel 1 exit /b 1
)
popd
exit /b 0
