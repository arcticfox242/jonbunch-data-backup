#!/bin/bash
# Builds JonBunch_Backup.exe : 32-bit Windows program, no C runtime, runs on Windows 7/8/10/11 (32 and 64-bit).
# Needs:  pip install ziglang      (provides the compiler, resource compiler, linker and dlltool)
set -e
cd "$(dirname "$0")"
ZD=$(python3 -c "import ziglang,os;print(os.path.dirname(ziglang.__file__))")
mkdir -p build/imp
for d in kernel32 user32 gdi32 shell32 shlwapi ole32 oleaut32 advapi32 msimg32; do
  [ -f build/imp/$d.lib ] || python3 -m ziglang dlltool -m i386 -k -d $ZD/lib/libc/mingw/lib32/$d.def -l build/imp/$d.lib
done
cd src
Z="python3 -m ziglang cc -target x86-windows-gnu"
FL="-c -O2 -fno-builtin -fno-stack-protector -march=i686 -mno-sse -mno-sse2 -mno-mmx -Wall -Wno-unused-function -Wno-unused-variable -Wno-macro-redefined -D_WIN32_WINNT=0x0601"
python3 -m ziglang rc /fo app.res app.rc
for f in util engine snap ui rt; do $Z $FL $f.c -o $f.o; done
python3 -m ziglang lld-link /nologo /subsystem:windows,5.01 /entry:WinMainCRTStartup /machine:x86 /dynamicbase /nxcompat /nodefaultlib \
  /map:../JonBunch_Backup.map /out:../JonBunch_Backup.exe /libpath:../build/imp ui.o engine.o snap.o util.o rt.o app.res \
  kernel32.lib user32.lib gdi32.lib shell32.lib shlwapi.lib ole32.lib oleaut32.lib advapi32.lib msimg32.lib
echo "built:"; ls -la ../JonBunch_Backup.exe
