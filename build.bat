@echo off
rem Build the C++ dealer program dealer.exe (MinGW g++, C++17, no third-party libraries)
cd /d "%~dp0"
g++ -O3 -std=c++17 -Wall -Wextra -o dealer.exe core\dealer.cpp core\planner.cpp core\rules.cpp core\reach.cpp core\eval.cpp core\search.cpp
if errorlevel 1 (
    echo Build failed, see the errors above.
    exit /b 1
)
echo Built dealer.exe
