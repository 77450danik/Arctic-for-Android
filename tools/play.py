"""play.py CLIP [seconds]: plays a clip of C:\\windows\\temp\\video in the test Chrome (tools/chrome-test.sh, muted), full
window; says what decoded it, how many pictures were dropped and what the phone's processors did. The clips have no sound."""
import subprocess
import sys
import time

sys.argv, args = sys.argv[:1], sys.argv[1:]
from cdp import call, evaluate, events

sys.stdout.reconfigure(encoding='utf-8')
clip, seconds = args[0], int((args[1:] or ['10'])[0])
call('Media.enable')
call('Page.navigate', url='about:blank')
time.sleep(1)
call('Page.navigate', url='file:///C:/windows/temp/video/v.html#' + clip)
time.sleep(4)
query = ("(()=>{const v=document.querySelector('video'),q=v.getVideoPlaybackQuality();return {total:q.totalVideoFrames,"
         "dropped:q.droppedVideoFrames,t:v.currentTime,w:v.videoWidth,h:v.videoHeight,paused:v.paused,muted:v.muted,"
         "error:v.error&&v.error.message}})()")
a, start = evaluate(query), time.time()
top = subprocess.run(['adb', 'shell', f'top -b -d {seconds} -n 2 -o %CPU,ARGS | grep -E "chrome.exe|dwm.exe|codec" | tail -40'],
                     capture_output=True, text=True).stdout
b, took = evaluate(query), time.time() - start
print(clip, b)
print(f"{(b['total'] - a['total']) / took:.1f} pictures a second, dropped {b['dropped'] - a['dropped']} of {b['total'] - a['total']}")
kinds, rows = {}, [line.split(None, 1) for line in top.splitlines()]
for cpu, command in rows[len(rows) // 2:]:
    if 'chrome.exe' in command:
        kind = next((x for x in ('gpu-process', 'renderer', 'utility', 'crashpad') if '--type=' + x in command), 'browser')
    else:
        kind = command.replace('\\', '/').split('/')[-1].split()[0][:28]
    kinds[kind] = kinds.get(kind, 0) + float(cpu)
print('processors, % of one:', {k: round(v) for k, v in sorted(kinds.items(), key=lambda x: -x[1]) if v >= 1})
evaluate('1')
seen = {}
for m in events:
    if m.get('method') == 'Media.playerPropertiesChanged':
        for p in m['params']['properties']:
            seen[p['name']] = p['value']
print('decoder in Chrome:', seen.get('kVideoDecoderName'))
