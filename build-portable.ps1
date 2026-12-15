param([string]$bin=(Get-ChildItem "$PSScriptRoot\..\toolchain\llvm-*"-Directory|Select-Object -First 1).FullName+'\bin')
Set-Location $PSScriptRoot
$ErrorActionPreference='Stop'
New-Item build -ItemType Directory -Force |Out-Null
$env:PATH="$bin;$env:PATH"
& "$bin\windres.exe" -I src src/app.rc -O coff -o build/app.res
if($LASTEXITCODE){throw 'windres'}
$flags='-std=c++17 -O2 -DUNICODE -D_UNICODE -DNDEBUG -DGDIPVER=0x0110 -Wno-pragma-pack -Wno-ignored-attributes -fms-extensions -c'
$tasks=@()
Get-ChildItem src/*.cpp |ForEach-Object {
 $obj="build/$($_.BaseName).o"
 if((Test-Path $obj) -and (Get-Item $obj).LastWriteTime -gt $_.LastWriteTime -and !(Get-ChildItem src/*.h|Where-Object LastWriteTime -gt (Get-Item $obj).LastWriteTime)){return}
 $tasks+=Start-Process "$bin\clang++.exe" -ArgumentList "$flags src/$($_.Name) -o $obj" -WindowStyle Hidden -PassThru -RedirectStandardError "build/$($_.BaseName).err"
}
foreach($t in $tasks){$t.WaitForExit()}
Get-Content build/*.err | Select-String 'error:|warning:' |Select-Object -First 40
if($tasks|Where-Object ExitCode -ne 0){throw 'compile'}
$objs=(Get-ChildItem build/*.o).FullName
& "$bin\clang++.exe" -municode -mwindows -static -s -o build/GroupedTaskView.exe $objs build/app.res -lgdiplus -ldwmapi -luser32 -lgdi32 -lshell32 -lshlwapi -lole32 -loleaut32 -lversion -luxtheme -lwinmm -ladvapi32 -lcomctl32 -luuid -lpropsys
if($LASTEXITCODE){throw 'link'}
