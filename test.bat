@echo off
setlocal
cd /d "%~dp0"
call .\build.bat
if errorlevel 1 exit /b 1
set "CORE=core\eval.cpp core\search.cpp core\reach.cpp core\rules.cpp"
set "CXX=g++ -std=c++17 -O2 -Wall -Wextra"
%CXX% tests\eval_test.cpp %CORE% -o eval_test.exe
if errorlevel 1 exit /b 1
.\eval_test.exe
if errorlevel 1 exit /b 1
%CXX% tests\bag_test.cpp -o bag_test.exe
if errorlevel 1 exit /b 1
.\bag_test.exe
if errorlevel 1 exit /b 1
%CXX% tests\search_test.cpp %CORE% -o search_test.exe
if errorlevel 1 exit /b 1
.\search_test.exe
if errorlevel 1 exit /b 1
%CXX% tests\planner_test.cpp core\planner.cpp %CORE% -o planner_test.exe
if errorlevel 1 exit /b 1
.\planner_test.exe
if errorlevel 1 exit /b 1
python -m unittest discover -s tests -p "test_*.py"
exit /b %errorlevel%
