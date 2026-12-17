# run.sh 'C:\program.exe' [args...]: runs a program in the session on the phone and prints what it wrote (tools/win.sh)
cd "$(dirname "$0")"; prog=$1; shift; exec bash tools/win.sh "\"$prog\" $*"
