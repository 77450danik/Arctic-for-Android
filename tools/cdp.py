"""Drives Chrome on the phone through its debugging port, for tests (tools/chrome-test.sh starts it, in a profile of its own).
cdp.py open URL | eval JS | text [selector]"""
import json, sys, time, urllib.request
sys.path.insert(0, 'F:/projects/pixel6y-build/tools/py')
import websocket
def pages(): return [t for t in json.load(urllib.request.urlopen('http://127.0.0.1:9333/json', timeout=10)) if t['type'] == 'page']
ws = websocket.create_connection(pages()[0]['webSocketDebuggerUrl'], timeout=60, suppress_origin=True); n = 0; events = []
def call(method, **params):
    global n; n += 1; ws.send(json.dumps({'id': n, 'method': method, 'params': params}))
    while True:
        m = json.loads(ws.recv())
        if m.get('id') == n: return m.get('result', m)
        events.append(m)
def evaluate(js): r = call('Runtime.evaluate', expression=js, returnByValue=True, awaitPromise=True, userGesture=True); return r.get('result', r).get('value', r)
if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    if sys.argv[1] == 'open': print(call('Page.navigate', url=sys.argv[2])); time.sleep(float(sys.argv[3]) if len(sys.argv) > 3 else 5)
    elif sys.argv[1] == 'eval': print(evaluate(sys.argv[2]))
    else: print(evaluate('''(function t(n){return [...n.childNodes].map(c=>c.nodeType==3?c.data:(c.shadowRoot?t(c.shadowRoot):'')+(/STYLE|SCRIPT/.test(c.tagName)?'':t(c))+(/^(DIV|TR|LI|H\\d|P|UL)$/.test(c.tagName)?'\\n':' ')).join('')})(document.body)'''))
