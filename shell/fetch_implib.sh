# Runs in WSL: the import libraries of our Wine, for build_shell.py
D=/f/projects/pixel6y-build/implib; mkdir -p $D; cd /root/pixel6y/build
cp dlls/*/aarch64-windows/lib*.a $D/ 2>/dev/null; cp libs/*/aarch64-windows/lib*.a $D/ 2>/dev/null
find . -name 'stdole2.tlb' -size +0 -exec cp {} $D/ \;
ls $D | wc -l
exit 0
