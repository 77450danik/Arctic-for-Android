# latency.sh 'x y' ['x y' ...]: taps the desktop and prints when its frames showed after each tap, in ms
export MSYS_NO_PATHCONV=1; B=F:/projects/pixel6y-build/tools
if [ ! -e $B/mono ]; then echo '#include <time.h>
#include <stdio.h>
int main(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);printf("%lld\n",t.tv_sec*1000000000ll+t.tv_nsec);}' > $B/mono.c
F:/android-sdk/ndk/29.0.14206865/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe --target=aarch64-linux-android30 -O2 -o $B/mono $B/mono.c; fi
adb push $B/mono /data/local/tmp/mono >/dev/null 2>&1
D=$(adb shell dumpsys display | grep -o 'mDisplayId=[0-9]*' | sort -u | tail -1 | cut -d= -f2)
for p in "$@"; do
adb shell "chmod 755 /data/local/tmp/mono; logcat -c; t=\$(/data/local/tmp/mono); input touchscreen -d $D tap $p; sleep ${W:-4}; echo t \$t; logcat -d -s ArcticHost:V | grep -o 'frame [0-9]*'" | python -c "
import sys
t=0;f=[]
for l in sys.stdin:
    a=l.split()
    if a and a[0]=='t': t=int(a[1])
    elif a and a[0]=='frame': f.append((int(a[1])-t)/1e6)
f=[x for x in f if x>0]; g=[]
for x in f:
    if g and x-g[-1][1]<60: g[-1][1]=x; g[-1][2]+=1
    else: g.append([x,x,1])
print('tap $p:', '  '.join('%d-%d (%d)'%tuple(x) for x in g))"
done
