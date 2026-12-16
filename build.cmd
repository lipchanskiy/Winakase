@echo off
rem Configure and build winakase-shell with MSVC + Qt 6.12 (Ninja).
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build\CMakeCache.txt (
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH=C:/Qt/6.12.1/msvc2022_64 -DCMAKE_CXX_COMPILER=cl || exit /b 1
)
cmake --build build || exit /b 1
