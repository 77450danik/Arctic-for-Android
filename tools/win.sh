# win.sh 'command line': runs it with cmd.exe in the Windows session on the phone, prints its output, returns its code
# (any command of cmd; %VAR%, && and > work; the session must be running, asleep or not)
export MSYS_NO_PATHCONV=1
Q=$(printf '%s' "$*" | sed "s/'/'\\\\''/g")
R=$(adb shell "content call --uri content://com.arctic.windows.output --method run --arg '$Q'" 2>&1)
adb shell run-as com.arctic.windows cat files/command.log
case "$R" in *code=*) exit $(echo "$R" | sed 's/.*code=\(-\{0,1\}[0-9]*\).*/\1/') ;; *) echo "$R" >&2; exit 1 ;; esac
