# Builds the commands into F:/projects/pixel6y-build/cmd, natively: tools.c under its names, then busybox, curl and ssh
# from F:/projects/pixel6y-build/dev (get.sh there). All of it has to stay near 10 MB.
set -e
cd "$(dirname "$0")"; O=/f/projects/pixel6y-build/cmd; D=/f/projects/pixel6y-build/dev; mkdir -p $O; rm -rf $O/*
CC="D:/WORK_YT/project arctic/tools/llvm-mingw/bin/aarch64-w64-mingw32-clang.exe"
"$CC" -Os -s -Wall -municode -fno-asynchronous-unwind-tables -Wl,--gc-sections -o F:/projects/pixel6y-build/cmd/tree.exe \
  tools.c findstr.c robocopy.c -lws2_32 -liphlpapi -ldnsapi -luser32 -ladvapi32 -lbcrypt -lcrypt32
for n in robocopy comp forfiles findstr takeown replace mode tracert nslookup getmac route clip shutdown setx doskey arp certutil tar unzip sh; do cp $O/tree.exe $O/$n.exe; done
cp $D/busybox64a.exe $O/busybox.exe  # grep, sed, awk, vi and the rest: "busybox <name>"
python - <<'E'
import zipfile
D, O = 'F:/projects/pixel6y-build/dev/', 'F:/projects/pixel6y-build/cmd/'
for archive, names in (('ssh.zip', ('ssh.exe', 'scp.exe', 'ssh-keygen.exe', 'libcrypto.dll')), ('curl.zip', ('curl.exe', 'curl-ca-bundle.crt'))):
    with zipfile.ZipFile(D + archive) as z:
        for info in z.infolist():
            name = info.filename.split('/')[-1]
            if name.lower() in names: open(O + name, 'wb').write(z.read(info))
E
ls -la $O | awk '{print $5, $NF}'; du -ch $O/* | tail -1; tar -czf - -C $O . | wc -c
