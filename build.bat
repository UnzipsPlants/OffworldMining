@echo off
call "D:\Games\EpicGames\UE_5.8\Engine\Build\BatchFiles\Build.bat" OffworldMiningEditor Win64 Development -Project="D:\Source\Repos\OffworldMining\OffworldMining.uproject" -WaitMutex -architecture=x64
set RESULT=%ERRORLEVEL%
echo.
if %RESULT% EQU 0 (
    echo ===== BOUWEN GESLAAGD =====
) else (
    echo ===== BOUWEN MISLUKT, code %RESULT% =====
)
pause
exit /b %RESULT%