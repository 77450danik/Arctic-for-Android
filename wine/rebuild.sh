# Runs in WSL: lays the Android modules over the tree and builds what changed
export LC_ALL=C LANG=C
cd /root/pixel6y/src || exit 1
list() { git ls-files -co --exclude-standard | grep "Makefile.in$" | sort | xargs cat configure.ac | md5sum; }
before=$(cat ../makefiles.md5 2>/dev/null)
python3 "/f/projects/pixel 6y/windows-arm64/wine/overlay.py" || exit 1
now=$(list)
if [ "$before" != "$now" ]; then
  git add -A; perl tools/make_makefiles > /dev/null && autoreconf -fi 2>&1 | grep -i error; list > ../makefiles.md5; export RECONF=1
fi
bash "/f/projects/pixel 6y/windows-arm64/wine/build.sh"
