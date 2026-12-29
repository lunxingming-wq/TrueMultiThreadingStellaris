@echo off
setlocal enabledelayedexpansion

where cl >nul 2>&1
if not errorlevel 1 goto :msvc_ready

set "VCVARS="
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
    )
)
if not defined VCVARS (
    for %%D in (C D E F) do (
        for %%Y in (2026 18 2022 2019) do (
            for %%E in (Community Professional Enterprise BuildTools Preview) do (
                if not defined VCVARS if exist "%%D:\Program Files\Microsoft Visual Studio\%%Y\%%E\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%D:\Program Files\Microsoft Visual Studio\%%Y\%%E\VC\Auxiliary\Build\vcvars64.bat"
                if not defined VCVARS if exist "%%D:\Program Files (x86)\Microsoft Visual Studio\%%Y\%%E\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%D:\Program Files (x86)\Microsoft Visual Studio\%%Y\%%E\VC\Auxiliary\Build\vcvars64.bat"
                if not defined VCVARS if exist "%%D:\VisualStudio\%%Y\%%E\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%D:\VisualStudio\%%Y\%%E\VC\Auxiliary\Build\vcvars64.bat"
            )
        )
        if not defined VCVARS if exist "%%D:\VisualStudio\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%D:\VisualStudio\VC\Auxiliary\Build\vcvars64.bat"
    )
)
if not defined VCVARS (
    echo [ERROR] Could not locate Visual Studio C++ x64 build tools ^(vcvars64.bat^).
    echo         Install "Desktop development with C++" ^(MSVC v143 x64^) in Visual Studio 2022 / Build Tools,
    echo         or download prebuilt version.dll directly from GitHub Releases.
    exit /b 1
)
echo [0/7] Initializing MSVC x64 toolchain: "%VCVARS%"
call "%VCVARS%" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize "%VCVARS%".
    exit /b 1
)

:msvc_ready

set "ROOT=%~dp0"
set "BUILD=%ROOT%build"
set "OBJ=%BUILD%\obj"
if not exist "%BUILD%" mkdir "%BUILD%"
if not exist "%OBJ%" mkdir "%OBJ%"

echo [1/7] Generating version.dll forwarder stub import lib...
lib /nologo /MACHINE:X64 /DEF:"%ROOT%src\sys_version_stub.def" /OUT:"%OBJ%\sys_version_stub.lib"
if errorlevel 1 exit /b 1

echo [2/7] Assembling trampoline.asm and month_edge_thunk.asm with ml64...
ml64 /nologo /c /Fo"%OBJ%\trampoline.obj" "%ROOT%src\trampoline.asm"
if errorlevel 1 exit /b 1
ml64 /nologo /c /Fo"%OBJ%\month_edge_thunk.obj" "%ROOT%src\month_edge_thunk.asm"
if errorlevel 1 exit /b 1
ml64 /nologo /c /Fo"%OBJ%\wave3_thunk.obj" "%ROOT%src\wave3_thunk.asm"
if errorlevel 1 exit /b 1

set "MIMALLOC_INC="
set "MIMALLOC_OBJ="
if exist "%ROOT%third_party\mimalloc\src\static.c" (
    echo [3/7] Compiling Microsoft mimalloc static.c [/O2 /MT /DNDEBUG /DMI_STATIC_LIB /DMI_BUILD_RELEASE /DMI_DEBUG=0 /DMI_WIN_USE_FLS]...
    cl /nologo /c /O2 /Oi /MT /W3 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /DMI_STATIC_LIB /DMI_BUILD_RELEASE /DMI_DEBUG=0 ^
        /DMI_WIN_USE_FLS /DMI_SKIP_COLLECT_ON_EXIT /DMI_USE_RTLGENRANDOM ^
        /I"%ROOT%third_party\mimalloc\include" ^
        /Fo"%OBJ%\mimalloc_static.obj" ^
        "%ROOT%third_party\mimalloc\src\static.c"
    if errorlevel 1 exit /b 1
    set "MIMALLOC_INC=/I"%ROOT%third_party\mimalloc\include""
    set "MIMALLOC_OBJ="%OBJ%\mimalloc_static.obj""
) else (
    echo [3/7] WARNING: third_party\mimalloc\src\static.c not found yet
)

echo [4/7] Compiling stellaris_mt C++20 universal core, v4.6.2 (20 modules) and v3.14 (9 modules) (/O2 /MT /W4 /std:c++20)...
cl /nologo /c /O2 /Oi /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
    /DMI_STATIC_LIB /DMI_BUILD_RELEASE /DMI_DEBUG=0 ^
    /DMTS_ENABLE_OPT_AI /DMTS_ENABLE_OPT_DAILY /DMTS_ENABLE_OPT_MICRO ^
    /DMTS_ENABLE_OPT_S4_DAILY /DMTS_ENABLE_OPT_S4_MICRO /DMTS_ENABLE_OPT_S4_AI ^
    /DMTS_ENABLE_OPT_S5_DAILY /DMTS_ENABLE_OPT_S6_RENDER ^
    /DMTS_ENABLE_OPT_S7_MONTHLY /DMTS_ENABLE_OPT_S7_INTERIOR /DMTS_ENABLE_OPT_S7_POPMOD ^
    /DMTS_ENABLE_OPT_S8_DAILY /DMTS_ENABLE_OPT_S9_COMBAT ^
    /DMTS_ENABLE_V314_MODULES ^
    /I"%ROOT%src" !MIMALLOC_INC! /Fo"%OBJ%\\" ^
    "%ROOT%src\config.cpp" ^
    "%ROOT%src\hook.cpp" ^
    "%ROOT%src\mem_diag.cpp" ^
    "%ROOT%src\month_edge_diag.cpp" ^
    "%ROOT%src\lab_modules.cpp" ^
    "%ROOT%src\diag_full_dump.cpp" ^
    "%ROOT%src\fix_stale_modifier_refs.cpp" ^
    "%ROOT%src\opt_distance_sort.cpp" ^
    "%ROOT%src\opt_combat_sweep.cpp" ^
    "%ROOT%src\opt_fleet_ahead.cpp" ^
    "%ROOT%src\opt_idle_fleet.cpp" ^
    "%ROOT%src\opt_fleet_totals.cpp" ^
    "%ROOT%src\opt_file_index.cpp" ^
    "%ROOT%src\opt_load_lookup.cpp" ^
    "%ROOT%src\opt_log_lines.cpp" ^
    "%ROOT%src\opt_ui_refresh.cpp" ^
    "%ROOT%src\diag_heap_guard.cpp" ^
    "%ROOT%src\heap_quarantine.cpp" ^
    "%ROOT%src\diag_wave3.cpp" ^
    "%ROOT%src\topology.cpp" ^
    "%ROOT%src\target_detect.cpp" ^
    "%ROOT%src\probe.cpp" ^
    "%ROOT%src\opt_distmatrix.cpp" ^
    "%ROOT%src\opt_allocator.cpp" ^
    "%ROOT%src\opt_scheduler.cpp" ^
    "%ROOT%src\opt_ai.cpp" ^
    "%ROOT%src\opt_daily.cpp" ^
    "%ROOT%src\opt_micro.cpp" ^
    "%ROOT%src\opt_s4_daily.cpp" ^
    "%ROOT%src\opt_s4_micro.cpp" ^
    "%ROOT%src\opt_s4_ai.cpp" ^
    "%ROOT%src\opt_s5_daily.cpp" ^
    "%ROOT%src\opt_s6_render.cpp" ^
    "%ROOT%src\opt_s7m_species_ethic.cpp" ^
    "%ROOT%src\opt_s7m_army.cpp" ^
    "%ROOT%src\opt_s7m_colony.cpp" ^
    "%ROOT%src\opt_s7m_border.cpp" ^
    "%ROOT%src\opt_s7_monthly.cpp" ^
    "%ROOT%src\opt_s7_interior.cpp" ^
    "%ROOT%src\opt_s7_popmod.cpp" ^
    "%ROOT%src\opt_s8a_popmod_lazy.cpp" ^
    "%ROOT%src\opt_s8b_fleet_serial.cpp" ^
    "%ROOT%src\opt_s8c_pop_daily.cpp" ^
    "%ROOT%src\opt_s8d_storm_vis.cpp" ^
    "%ROOT%src\opt_s8_daily.cpp" ^
    "%ROOT%src\opt_s9a_phase4_fleet.cpp" ^
    "%ROOT%src\opt_s9b_weapon_target.cpp" ^
    "%ROOT%src\opt_s9c_ship_dmgmath.cpp" ^
    "%ROOT%src\opt_s9d_sys3d_render.cpp" ^
    "%ROOT%src\opt_s9_combat.cpp" ^
    "%ROOT%src\opt_auto_survey.cpp" ^
    "%ROOT%src\opt_design_memo.cpp" ^
    "%ROOT%src\opt_modnode_lazy.cpp" ^
    "%ROOT%src\opt_modnode_fast.cpp" ^
    "%ROOT%src\opt_wave3.cpp" ^
    "%ROOT%src\v314\v314_dispatch.cpp" ^
    "%ROOT%src\v314\opt_v314_allocator.cpp" ^
    "%ROOT%src\v314\opt_v314_fastmath.cpp" ^
    "%ROOT%src\v314\opt_v314_distmatrix.cpp" ^
    "%ROOT%src\v314\opt_v314_scheduler.cpp" ^
    "%ROOT%src\v314\opt_v314_ai.cpp" ^
    "%ROOT%src\v314\opt_v314_daily.cpp" ^
    "%ROOT%src\v314\opt_v314_micro.cpp" ^
    "%ROOT%src\v314\opt_v314_pops_trade.cpp" ^
    "%ROOT%src\v314\opt_v314_render.cpp" ^
    "%ROOT%src\dllmain.cpp"
if errorlevel 1 exit /b 1

echo [5/7] Linking universal stellaris_mt.dll (with all 17 version.dll proxy forwards)...
link /nologo /DLL /OPT:REF /OPT:ICF /PDBALTPATH:%%_PDB%% ^
    /DEF:"%ROOT%src\version_proxy.def" ^
    /OUT:"%BUILD%\stellaris_mt.dll" ^
    /IMPLIB:"%OBJ%\stellaris_mt.lib" ^
    "%OBJ%\trampoline.obj" ^
    "%OBJ%\month_edge_thunk.obj" ^
    "%OBJ%\wave3_thunk.obj" ^
    "%OBJ%\config.obj" ^
    "%OBJ%\hook.obj" ^
    "%OBJ%\mem_diag.obj" ^
    "%OBJ%\month_edge_diag.obj" ^
    "%OBJ%\lab_modules.obj" ^
    "%OBJ%\fix_stale_modifier_refs.obj" ^
    "%OBJ%\opt_distance_sort.obj" ^
    "%OBJ%\opt_combat_sweep.obj" ^
    "%OBJ%\opt_fleet_ahead.obj" ^
    "%OBJ%\opt_idle_fleet.obj" ^
    "%OBJ%\opt_fleet_totals.obj" ^
    "%OBJ%\opt_file_index.obj" ^
    "%OBJ%\opt_load_lookup.obj" ^
    "%OBJ%\opt_log_lines.obj" ^
    "%OBJ%\opt_ui_refresh.obj" ^
    "%OBJ%\diag_full_dump.obj" ^
    "%OBJ%\diag_heap_guard.obj" ^
    "%OBJ%\heap_quarantine.obj" ^
    "%OBJ%\diag_wave3.obj" ^
    "%OBJ%\topology.obj" ^
    "%OBJ%\target_detect.obj" ^
    "%OBJ%\probe.obj" ^
    "%OBJ%\opt_distmatrix.obj" ^
    "%OBJ%\opt_allocator.obj" ^
    "%OBJ%\opt_scheduler.obj" ^
    "%OBJ%\opt_ai.obj" ^
    "%OBJ%\opt_daily.obj" ^
    "%OBJ%\opt_micro.obj" ^
    "%OBJ%\opt_s4_daily.obj" ^
    "%OBJ%\opt_s4_micro.obj" ^
    "%OBJ%\opt_s4_ai.obj" ^
    "%OBJ%\opt_s5_daily.obj" ^
    "%OBJ%\opt_s6_render.obj" ^
    "%OBJ%\opt_s7m_species_ethic.obj" ^
    "%OBJ%\opt_s7m_army.obj" ^
    "%OBJ%\opt_s7m_colony.obj" ^
    "%OBJ%\opt_s7m_border.obj" ^
    "%OBJ%\opt_s7_monthly.obj" ^
    "%OBJ%\opt_s7_interior.obj" ^
    "%OBJ%\opt_s7_popmod.obj" ^
    "%OBJ%\opt_s8a_popmod_lazy.obj" ^
    "%OBJ%\opt_s8b_fleet_serial.obj" ^
    "%OBJ%\opt_s8c_pop_daily.obj" ^
    "%OBJ%\opt_s8d_storm_vis.obj" ^
    "%OBJ%\opt_s8_daily.obj" ^
    "%OBJ%\opt_s9a_phase4_fleet.obj" ^
    "%OBJ%\opt_s9b_weapon_target.obj" ^
    "%OBJ%\opt_s9c_ship_dmgmath.obj" ^
    "%OBJ%\opt_s9d_sys3d_render.obj" ^
    "%OBJ%\opt_s9_combat.obj" ^
    "%OBJ%\opt_auto_survey.obj" ^
    "%OBJ%\opt_design_memo.obj" ^
    "%OBJ%\opt_modnode_lazy.obj" ^
    "%OBJ%\opt_modnode_fast.obj" ^
    "%OBJ%\opt_wave3.obj" ^
    "%OBJ%\v314_dispatch.obj" ^
    "%OBJ%\opt_v314_allocator.obj" ^
    "%OBJ%\opt_v314_fastmath.obj" ^
    "%OBJ%\opt_v314_distmatrix.obj" ^
    "%OBJ%\opt_v314_scheduler.obj" ^
    "%OBJ%\opt_v314_ai.obj" ^
    "%OBJ%\opt_v314_daily.obj" ^
    "%OBJ%\opt_v314_micro.obj" ^
    "%OBJ%\opt_v314_pops_trade.obj" ^
    "%OBJ%\opt_v314_render.obj" ^
    "%OBJ%\dllmain.obj" ^
    !MIMALLOC_OBJ! ^
    "%OBJ%\sys_version_stub.lib" ^
    kernel32.lib user32.lib advapi32.lib bcrypt.lib
if errorlevel 1 exit /b 1

copy /Y "%BUILD%\stellaris_mt.dll" "%BUILD%\version.dll" >nul
if exist "%BUILD%\stellaris_mt.ini" exit /b 1

echo [6/7] Building standalone self-test executables (34 suites)...
cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
    /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_hook.exe" ^
    "%ROOT%test\test_hook.cpp" ^
    "%OBJ%\trampoline.obj" ^
    "%OBJ%\month_edge_thunk.obj" ^
    "%OBJ%\config.obj" ^
    "%OBJ%\hook.obj" ^
    "%OBJ%\mem_diag.obj" ^
    "%OBJ%\month_edge_diag.obj" ^
    "%OBJ%\topology.obj" ^
    "%OBJ%\target_detect.obj" ^
    "%OBJ%\probe.obj" ^
    /link kernel32.lib user32.lib
if errorlevel 1 exit /b 1

if exist "%ROOT%test\test_target_detect.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_target_detect.exe" ^
        "%ROOT%test\test_target_detect.cpp" ^
        "%OBJ%\trampoline.obj" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\mem_diag.obj" ^
        "%OBJ%\topology.obj" ^
        "%OBJ%\target_detect.obj" ^
        "%OBJ%\probe.obj" ^
        "%OBJ%\v314_dispatch.obj" ^
        "%OBJ%\opt_v314_allocator.obj" ^
        "%OBJ%\opt_v314_fastmath.obj" ^
        "%OBJ%\opt_v314_distmatrix.obj" ^
        "%OBJ%\opt_v314_scheduler.obj" ^
        "%OBJ%\opt_v314_ai.obj" ^
        "%OBJ%\opt_v314_daily.obj" ^
        "%OBJ%\opt_v314_micro.obj" ^
        "%OBJ%\opt_v314_pops_trade.obj" ^
        "%OBJ%\opt_v314_render.obj" ^
        !MIMALLOC_OBJ! ^
        /link kernel32.lib user32.lib advapi32.lib bcrypt.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_distmatrix.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_distmatrix.exe" ^
        "%ROOT%test\test_distmatrix.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_distmatrix.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_allocator.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /DMI_STATIC_LIB /DMI_BUILD_RELEASE /DMI_DEBUG=0 ^
        /I"%ROOT%src" !MIMALLOC_INC! /Fo"%OBJ%\\" /Fe"%BUILD%\test_allocator.exe" ^
        "%ROOT%test\test_allocator.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_allocator.obj" ^
        !MIMALLOC_OBJ! ^
        /link kernel32.lib user32.lib advapi32.lib bcrypt.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_scheduler.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_scheduler.exe" ^
        "%ROOT%test\test_scheduler.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\topology.obj" ^
        "%OBJ%\opt_scheduler.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_ai.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_ai.exe" ^
        "%ROOT%test\test_ai.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_ai.obj" ^
        "%OBJ%\diag_wave3.obj" ^
        "%OBJ%\wave3_thunk.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_daily.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_daily.exe" ^
        "%ROOT%test\test_daily.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_daily.obj" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\month_edge_thunk.obj" ^
        "%OBJ%\month_edge_diag.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_micro.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_micro.exe" ^
        "%ROOT%test\test_micro.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_micro.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s4_daily.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s4_daily.exe" ^
        "%ROOT%test\test_s4_daily.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s4_daily.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s4_micro.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s4_micro.exe" ^
        "%ROOT%test\test_s4_micro.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s4_micro.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s4_ai.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s4_ai.exe" ^
        "%ROOT%test\test_s4_ai.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s4_ai.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_load_guard.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_load_guard.exe" ^
        "%ROOT%test\test_load_guard.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s4_ai.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s5_daily.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s5_daily.exe" ^
        "%ROOT%test\test_s5_daily.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s5_daily.obj" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\month_edge_thunk.obj" ^
        "%OBJ%\month_edge_diag.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_month_edge_diag.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_month_edge_diag.exe" ^
        "%ROOT%test\test_month_edge_diag.cpp" ^
        "%OBJ%\month_edge_thunk.obj" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\month_edge_diag.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s6_render.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s6_render.exe" ^
        "%ROOT%test\test_s6_render.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s6_render.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s7m_species_ethic.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s7m_species_ethic.exe" ^
        "%ROOT%test\test_s7m_species_ethic.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s7m_species_ethic.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s7m_army.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s7m_army.exe" ^
        "%ROOT%test\test_s7m_army.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s7m_army.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s7m_colony.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s7m_colony.exe" ^
        "%ROOT%test\test_s7m_colony.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\mem_diag.obj" ^
        "%OBJ%\topology.obj" ^
        "%OBJ%\opt_s7m_colony.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s7m_border.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s7m_border.exe" ^
        "%ROOT%test\test_s7m_border.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s7m_border.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s7_interior.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s7_interior.exe" ^
        "%ROOT%test\test_s7_interior.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s7_interior.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s7_popmod.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s7_popmod.exe" ^
        "%ROOT%test\test_s7_popmod.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s7_popmod.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s8a_popmod_lazy.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s8a_popmod_lazy.exe" ^
        "%ROOT%test\test_s8a_popmod_lazy.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s8a_popmod_lazy.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s8b_fleet_serial.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s8b_fleet_serial.exe" ^
        "%ROOT%test\test_s8b_fleet_serial.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s8b_fleet_serial.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s8c_pop_daily.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s8c_pop_daily.exe" ^
        "%ROOT%test\test_s8c_pop_daily.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s8c_pop_daily.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s8d_storm_vis.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s8d_storm_vis.exe" ^
        "%ROOT%test\test_s8d_storm_vis.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\mem_diag.obj" ^
        "%OBJ%\topology.obj" ^
        "%OBJ%\opt_s8d_storm_vis.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s9a_phase4_fleet.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s9a_phase4_fleet.exe" ^
        "%ROOT%test\test_s9a_phase4_fleet.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s9a_phase4_fleet.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s9b_weapon_target.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s9b_weapon_target.exe" ^
        "%ROOT%test\test_s9b_weapon_target.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s9b_weapon_target.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s9c_ship_dmgmath.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s9c_ship_dmgmath.exe" ^
        "%ROOT%test\test_s9c_ship_dmgmath.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s9c_ship_dmgmath.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s9d_sys3d_render.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s9d_sys3d_render.exe" ^
        "%ROOT%test\test_s9d_sys3d_render.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s9d_sys3d_render.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_s9_umbrella.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_s9_umbrella.exe" ^
        "%ROOT%test\test_s9_umbrella.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_s9_combat.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_auto_survey.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_auto_survey.exe" ^
        "%ROOT%test\test_auto_survey.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_auto_survey.obj" ^
        "%OBJ%\diag_wave3.obj" ^
        "%OBJ%\wave3_thunk.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_history_audit.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_history_audit.exe" ^
        "%ROOT%test\test_history_audit.cpp"
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_design_memo.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_design_memo.exe" ^
        "%ROOT%test\test_design_memo.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_design_memo.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_wave3.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_wave3.exe" ^
        "%ROOT%test\test_wave3.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_wave3.obj" ^
        "%OBJ%\opt_auto_survey.obj" ^
        "%OBJ%\diag_wave3.obj" ^
        "%OBJ%\wave3_thunk.obj" ^
        /link kernel32.lib user32.lib advapi32.lib bcrypt.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_diag_full_dump.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_diag_full_dump.exe" ^
        "%ROOT%test\test_diag_full_dump.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\diag_full_dump.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_fix_stale_modifier_refs.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_fix_stale_modifier_refs.exe" ^
        "%ROOT%test\test_fix_stale_modifier_refs.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\fix_stale_modifier_refs.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_distance_sort.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_distance_sort.exe" ^
        "%ROOT%test\test_distance_sort.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_distance_sort.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_combat_sweep.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_combat_sweep.exe" ^
        "%ROOT%test\test_combat_sweep.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_combat_sweep.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_fleet_ahead.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_fleet_ahead.exe" ^
        "%ROOT%test\test_fleet_ahead.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_fleet_ahead.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_idle_fleet.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_idle_fleet.exe" ^
        "%ROOT%test\test_idle_fleet.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_idle_fleet.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_fleet_totals.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_fleet_totals.exe" ^
        "%ROOT%test\test_fleet_totals.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_fleet_totals.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_file_index.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_file_index.exe" ^
        "%ROOT%test\test_file_index.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_file_index.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_load_lookup.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_load_lookup.exe" ^
        "%ROOT%test\test_load_lookup.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_load_lookup.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_log_lines.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_log_lines.exe" ^
        "%ROOT%test\test_log_lines.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_log_lines.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_ui_refresh.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_ui_refresh.exe" ^
        "%ROOT%test\test_ui_refresh.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_ui_refresh.obj" ^
        /link kernel32.lib user32.lib advapi32.lib
    if errorlevel 1 exit /b 1
)
if exist "%ROOT%test\test_diag_heap_guard.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_diag_heap_guard.exe" ^
        "%ROOT%test\test_diag_heap_guard.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_allocator.obj" ^
        "%OBJ%\diag_heap_guard.obj" ^
    "%OBJ%\heap_quarantine.obj" ^
        !MIMALLOC_OBJ! ^
        /link kernel32.lib user32.lib advapi32.lib bcrypt.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_modnode_lazy.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_modnode_lazy.exe" ^
        "%ROOT%test\test_modnode_lazy.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_modnode_lazy.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_modnode_fast.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_modnode_fast.exe" ^
        "%ROOT%test\test_modnode_fast.cpp" ^
        "%OBJ%\config.obj" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_modnode_fast.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_v314_alloc_math.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /DMI_STATIC_LIB /DMI_BUILD_RELEASE /DMI_DEBUG=0 ^
        /I"%ROOT%src" !MIMALLOC_INC! /Fo"%OBJ%\\" /Fe"%BUILD%\test_v314_alloc_math.exe" ^
        "%ROOT%test\test_v314_alloc_math.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_v314_allocator.obj" ^
        "%OBJ%\opt_v314_fastmath.obj" ^
        !MIMALLOC_OBJ! ^
        /link kernel32.lib user32.lib advapi32.lib bcrypt.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_v314_scheduler.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_v314_scheduler.exe" ^
        "%ROOT%test\test_v314_scheduler.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\topology.obj" ^
        "%OBJ%\opt_v314_scheduler.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_v314_graph_ai.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_v314_graph_ai.exe" ^
        "%ROOT%test\test_v314_graph_ai.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_v314_distmatrix.obj" ^
        "%OBJ%\opt_v314_ai.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_v314_daily_micro.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_v314_daily_micro.exe" ^
        "%ROOT%test\test_v314_daily_micro.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_v314_daily.obj" ^
        "%OBJ%\opt_v314_micro.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_v314_pops_trade.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_v314_pops_trade.exe" ^
        "%ROOT%test\test_v314_pops_trade.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_v314_pops_trade.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)

if exist "%ROOT%test\test_v314_render.cpp" (
    cl /nologo /O2 /EHsc /MT /W4 /std:c++20 /DNDEBUG /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
        /I"%ROOT%src" /Fo"%OBJ%\\" /Fe"%BUILD%\test_v314_render.exe" ^
        "%ROOT%test\test_v314_render.cpp" ^
        "%OBJ%\hook.obj" ^
        "%OBJ%\opt_v314_render.obj" ^
        /link kernel32.lib user32.lib
    if errorlevel 1 exit /b 1
)


echo.
echo [OK] Universal (v4.6.2 + v3.14.1592653) Build Succeeded:
echo   DLL  : %BUILD%\version.dll (and %BUILD%\stellaris_mt.dll)
echo   TESTS: see test\windows_test_suites.txt
endlocal
exit /b 0
