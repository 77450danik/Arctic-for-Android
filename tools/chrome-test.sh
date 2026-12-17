# chrome-test.sh flags...: Chrome in a profile of its own (C:\windows\temp\chrome-test), its debugging port at 127.0.0.1:9333 here
export MSYS_NO_PATHCONV=1; cd "$(dirname "$0")/.."
bash tools/win.sh 'taskkill /f /im chrome.exe & del C:\windows\temp\chrome.log' >/dev/null 2>&1; sleep 1
bash tools/win.sh "start \"\" /d C:\\windows\\temp \"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe\" --user-data-dir=C:\\windows\\temp\\chrome-test --no-first-run --no-default-browser-check --mute-audio --no-sandbox --remote-debugging-port=9333 --enable-logging --log-file=C:\\windows\\temp\\chrome.log --start-maximized $*" >/dev/null 2>&1
adb forward tcp:9333 tcp:9333 >/dev/null
for i in $(seq 30); do sleep 1; python -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:9333/json', timeout=2)" 2>/dev/null && exit 0; done; echo "Chrome did not start"; exit 1
