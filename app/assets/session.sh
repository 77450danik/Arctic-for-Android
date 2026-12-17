# The Windows session (SessionService): $1 is the application's files directory
F=$1
C=/sdcard/windows
NT=$F/nt
export HOME=$F/home TMPDIR=$F/tmp USER=User LOGNAME=User LANG=uk_UA.UTF-8 LC_ALL=uk_UA.UTF-8
export TZ=$(getprop persist.sys.timezone)
export NTPREFIX=$F/prefix NT_IMAGE_CACHE=$F/imagecache NT_REGISTRY_SAVE_PERIOD=30
export NTDEBUG=$(cat $F/ntdebug 2>/dev/null || echo fixme-all)
export LD_LIBRARY_PATH=$NT/lib:/system/lib64 PATH=$NT/usr/bin:/system/bin
export ARCTIC_DWM_SOCKET=$F/dwm.sock ARCTIC_HOST_SOCKET=$F/host.sock
# what Settings says of the phone
export ARCTIC_MODEL="$(getprop ro.product.manufacturer) $(getprop ro.product.model)" ARCTIC_SOC="$(getprop ro.soc.manufacturer) $(getprop ro.soc.model)"
B=; [ -x $NT/usr/bin/boost ] && [ ! -e $F/noboost ] && B=boost  # the faster cores: wine/boost.c
# a command from outside waits for C: and the shell: a program started earlier would keep the setup from ending
[ -n "$2" ] && { n=0; while [ ! -e $F/ready ] && [ $n -lt 600 ]; do sleep 0.2; n=$((n + 1)); done; shift; exec $B ntloader "$@" < /dev/null; }  # a program for the running session
say() { echo "session: $(date +%T) $*"; }
run() { timeout 300 $B ntloader "$@" < /dev/null || say "$1 $2 $3: exit $?"; }

rm -f $F/ready; mkdir -p $HOME $TMPDIR $NT_IMAGE_CACHE $NTPREFIX/dosdevices $C
[ -e $NT/usr/bin/ntloader ] || { say "no Windows files in $NT"; exit 1; }

# C: made anew when the system files changed
if [ "$(cat $NT/build 2>/dev/null)" != "$(cat $NTPREFIX/build 2>/dev/null)" ]; then
    say "setting up C:"
    new=1; [ -e $NTPREFIX/user.reg ] && new=
    rm -rf $NT_IMAGE_CACHE/* $NTPREFIX/.update-timestamp
    ln -sfn $C $NTPREFIX/dosdevices/c:
    ln -sfn / $NTPREFIX/dosdevices/z:
    NTDLLOVERRIDES="mscoree,mshtml=" run winboot.exe --init
    say "the registry"
    # the machine's always; the user's defaults once: what was set since is kept
    for reg in $NT/registry/machine/*.reg ${new:+$NT/registry/user/*.reg}; do [ -e "$reg" ] && run reg.exe import "Z:$reg"; done
    run reg.exe add 'HKCU\Software\Arctic\Runtime\Drivers' /v Graphics /d arctic /f
    [ -n "$new" ] && {
    run reg.exe add 'HKCU\Control Panel\Desktop' /v Wallpaper /d 'C:\Windows\Web\Wallpaper\Arctic\img0.jpg' /f
    run reg.exe add 'HKCU\Control Panel\Desktop' /v WallpaperStyle /d 10 /f
    }
    ntexec -w
    cp $NT/build $NTPREFIX/build
    say "C: is ready"
fi

# the shell's files on C: and its classes, again whenever one of them changed
shell=$(cd $NT/c/windows && ls -ln explorer.exe system32/* syswow64/* | awk '{print $5, $6, $7, $NF}' | md5sum)
if [ "$shell" != "$(cat $NTPREFIX/shell 2>/dev/null)" ]; then
    say "the shell"
    cp -r $NT/c/. $C/
    for sxs in $C/windows/winsxs/arm64_microsoft.windows.common-controls_*/comctl32.dll; do
        [ -e "$sxs" ] && cp $C/windows/system32/comctl32.dll "$sxs"
    done
    rm -f $C/windows/system32/explorer.exe
    for dll in shell32 browseui shdocvw zipfldr stobject; do
        [ -e $C/windows/system32/$dll.dll ] && LC_ALL=C LANG=C run regsvr32.exe /s $dll.dll
    done
    ntexec -w
    echo "$shell" > $NTPREFIX/shell
fi

# Chrome came with the distribution (ARCTIC WINDOWS.bat, onto a C: that had none): its registry, once
chrome=windows/temp/arctic-chrome.reg
[ -e $C/$chrome ] && { say "Chrome"; run reg.exe import "C:\\windows\\temp\\arctic-chrome.reg"; ntexec -w; rm -f $C/$chrome; }

# D: is the phone's storage; Z: (the root of Android) is only for the setup above
rm -f $NTPREFIX/dosdevices/z:; ln -sfn /sdcard $NTPREFIX/dosdevices/d:

say "starting"; touch $F/ready
NTDLLOVERRIDES="mscoree,mshtml=" run winboot.exe -r
$B ntloader wininit.exe < /dev/null
code=$?
say "wininit.exe ended: $code"
ntexec -k
exit $code
