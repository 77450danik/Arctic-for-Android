# Runs in WSL: the files the application gets: nt/ (Wine, registry, what goes onto C:), as nt.tar
set -e
A="/d/WORK_YT/project arctic"; B=/root/pixel6y; N=$B/out/nt; S=/f/projects/pixel6y-build/shell; W=$N/c/windows
rm -rf $N/c $N/registry; mkdir -p $W/system32 $W/Fonts $W/Resources/Themes/Mizu $W/Web/Wallpaper/Arctic $W/Media $W/resources/icons $N/registry
cp $S/explorer.exe $W/; cp $S/*.dll $W/system32/
mkdir -p $W/syswow64; cp ${S}32/uxtheme.dll $W/syswow64/  # title bars of 32-bit programs (SHELL_ARCH=i386 build_shell.py uxtheme)
cp /f/projects/pixel6y-build/cmd/* $W/system32/  # cmd/build.sh
cp /f/projects/pixel6y-build/settings/control.exe $W/system32/  # settings/build.sh
cp -r "$A/out/reactos/Windows/Resources/Themes/Mizu/." $W/Resources/Themes/Mizu/
cp "$A/WALLPAPER.jpg" $W/Web/Wallpaper/Arctic/img0.jpg; cp -r /f/projects/pixel6y-build/wallpapers/. $W/Web/Wallpaper/  # settings/icon.py
cp "$A"/out/reactos/Windows/Media/*.wav $W/Media/
mkdir -p $W/Resources/Icons && cp -r /f/projects/pixel6y-build/icons/Win11 $W/Resources/Icons/ && rm -rf $W/resources  # icons/make.py
cp "$A"/runtime/fonts/*.ttf "$A"/runtime/fonts/*.otf $W/Fonts/
python3 "$A/ci/wine-fonts.py" $N/usr/share/nt/fonts $W/Fonts || python3 -c "import fontTools" || echo "fontTools is missing"
[ -d /usr/share/fonts/liberation ] && python3 "$A/ci/windows-fonts.py" /usr/share/fonts/liberation $W/Fonts || echo "no Liberation fonts here"
for r in "$A"/runtime/registry/*.reg; do case "$(basename "$r")" in chrome.reg|browser.reg|dotnet.reg|wsl.reg|smbserver.reg|graphics.reg|games.reg|devices.reg) ;; *) cp "$r" $N/registry/ ;; esac; done
cp "/f/projects/pixel 6y/windows-arm64/settings/settings.reg" $N/registry/
python3 "/f/projects/pixel 6y/windows-arm64/wine/registry.py" $N/registry
# in All programs and pinned in Start (startui's default pins look for these names)
P="$N/c/ProgramData/Microsoft/Windows/Start Menu/Programs"; mkdir -p "$P"
python3 "$A/ci/mklnk.py" "$P/Arctic WordPad.lnk" 'C:\Program Files\Windows NT\Accessories\wordpad.exe'
python3 "$A/ci/mklnk.py" "$P/Paint.lnk" 'C:\windows\system32\mspaint.exe'
python3 "$A/ci/mklnk.py" "$P/Фотографії.lnk" 'C:\windows\system32\photos.exe'
date +%Y%m%d%H%M%S > $N/build
du -sh $N/c $N/usr $N/lib; ls $W/Fonts | wc -l
cd $B/out && tar -cf - nt | gzip -1 > /f/projects/pixel6y-build/nt.tar.gz; ls -la /f/projects/pixel6y-build/nt.tar.gz
