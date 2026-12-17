"""Module -> icon group -> picture: what tools/make-we10x-icons.py of Arctic leaves out, and what Windows 11 shows otherwise."""
ADD, OK, NO, DEL = '+emblems/emblem-added', '+emblems/emblem-checked', '+own/error', '+emblems/emblem-remove'
GO, ASK, GEAR, WEB = '+own/right', '+own/question', '+apps/preferences-system', '+emblems/emblem-web'
DRIVE, SYSDRIVE, CD, DOC, FOLDER = 'apps/drive-removable-media', 'apps/drive-removable-media^status/start-here', 'devices/media-optical', 'mimes/application-blank', 'places/folder'
NET, PRINTER, BIN, FULL, WINDOW = 'apps/preferences-system-network', 'devices/printer', 'places/user-trash', 'places/user-trash-full', 'apps/2402_msiexec.0'
PC, FAX, GLASS, DESK = 'devices/computer', 'devices/cups', 'apps/preferences-system-search', 'apps/preferences-desktop-theme'
TABLE = {
    'shell32': {
        8: DRIVE + '+devices/media-flash', 9: SYSDRIVE, 10: DRIVE + WEB, 11: DRIVE + NO, 13: 'devices/memory',
        20: FOLDER + '+' + WINDOW, 25: 'apps/system-run+own/right', 26: 'own/sleep', 27: DRIVE + OK, 28: 'own/power', 30: 'own/shortcut',
        34: FOLDER + WEB, 37: FOLDER + '+' + WINDOW, 40: 'status/start-here', 42: 'places/folder-library', 43: FOLDER + '+' + PC,
        45: 'own/leave', 46: FOLDER + '+' + GLASS, 47: 'apps/system-software-update', 48: 'preferences/preferences-desktop-screensaver',
        49: PC + NO, 54: DRIVE, 134: DOC + GEAR, 135: PC + '+' + GLASS, 139: PRINTER + ADD, 140: PRINTER + WEB, 141: PRINTER + '+' + DOC,
        142: FULL, 143: FULL, 144: FULL, 145: DOC + DEL, 146: FOLDER + GO, 147: FOLDER + '+actions/document-edit', 148: FOLDER + GEAR,
        160: 'apps/system-run+own/right', 161: BIN, 165: DRIVE, 166: DRIVE + '+' + GLASS, 167: DRIVE + '+own/chart', 168: PRINTER + OK,
        169: PRINTER + OK, 170: PRINTER + OK, 171: 'own/chart', 174: DOC + OK, 176: NET, 177: WINDOW + GEAR, 178: NET, 179: 'apps/system-software-update',
        180: 'preferences/cs-panel', 182: WINDOW + OK, 183: WINDOW, 184: WINDOW, 185: 'preferences/window-duplicate', 186: DOC, 187: DOC,
        193: FOLDER + WEB, 194: 'own/shield', 196: FAX, 197: FAX + OK, 198: FAX + OK, 199: FAX + WEB, 200: 'own/denied', 210: FOLDER + GEAR,
        221: 'own/power', 223: 'mimes/text-x-generic', 231: 'own/down', 232: 'own/down', 234: 'devices/device-harddisk-usb',
        241: DOC + GO, 242: DOC + '+actions/document-edit', 243: 'mimes/text-x-generic', 244: 'apps/web-browser', 246: 'own/play',
        247: 'places/folder-music' + WEB, 249: 'mimes/image-x-generic+own/play', 251: 'mimes/image-x-generic' + WEB, 252: PRINTER + '+mimes/image-x-generic',
        253: DOC + OK, 255: 'own/undo', 256: FOLDER + GO, 258: NET + ADD, 259: 'places/user-home', 260: CD + '+actions/document-edit', 261: CD + DEL,
        262: CD + NO, 263: 'own/question', 264: FOLDER + GO, 265: 'apps/internet-mail', 266: CD + GO, 270: DESK, 271: 'apps/system-software-install',
        272: FAX, 273: NET, 275: 'apps/baobab', 277: 'devices/audio-speakers', 280: 'apps/preferences-desktop-user', 282: 'own/tip', 284: 'own/contrast',
        289: DOC + ASK, 290: 'own/right', 292: 'devices/media-cdrom-audio' + ADD, 311: PRINTER + WEB, 312: DRIVE, 313: DRIVE, 316: 'devices/scanner',
        320: CD + GO, 325: 'own/leave', 326: FOLDER + '+' + WINDOW, 328: 'apps/system-run+own/right', 329: 'own/power', 331: NET + NO,
        337: FOLDER + '+' + GLASS, 338: DOC + NO, 512: 'apps/web-browser', 1001: 'own/tip', 1002: PRINTER + OK, 1003: PC + OK, 1004: DOC + ASK,
        1005: DOC + GO, 1006: PRINTER + '+' + DOC, 1007: DOC + OK, 1008: PRINTER + '+emblems/emblem-pause', 1009: PRINTER + '+own/play',
        1010: PRINTER, 1011: FAX, 1700: FOLDER + WEB, 8240: 'own/power', 16710: FULL, 16715: FULL, 16717: FULL, 16718: BIN, 16721: BIN,
        # the bin, empty and full, the drives without a disc
        31 + 1: BIN, 33: FULL, 222: 'devices/drive-optical', 278: 'apps/terminal', 151: 'mimes/text-x-install', 3: 'mimes/application-x-ms-dos-executable',
        153: 'mimes/application-x-bat'},
    'user32': {32512: WINDOW, 32513: 'own/error', 32514: 'own/question', 32515: 'own/warning', 32516: 'own/information', 32517: 'own/cmd', 32518: 'own/shield'},
    'imageres': {78: 'own/shield', 166: 'apps/file-manager'},
    'comctl32': {20: 'own/information', 22: 'own/information', 23: 'own/information', 25: 'own/warning', 26: 'own/warning', 28: 'own/error'},
    'explorer': {
        100: 'apps/file-manager', 101: FOLDER, 102: PRINTER, 103: 'places/user-desktop', 104: PRINTER + NO, 107: 'status/start-here', 108: BIN,
        109: 'own/information', 110: 'own/warning', 111: 'own/error', 205: PC, 250: 'own/left', 251: 'own/right', 252: FOLDER, 253: 'apps/web-browser',
        254: 'apps/internet-mail', 256: 'apps/internet-mail', 257: 'status/start-here'},
    'control': {1: 'apps/preferences-system'}, 'cmd': {1: 'own/cmd'}, 'notepad': {768: 'own/notepad'}, 'taskmgr': {1: 'apps/utilities-system-monitor'},
    'mspaint': {1: 'apps/gnome-paint'}, 'photos': {1: 'apps/eog'}, 'winfile': {100: 'apps/file-manager'}, 'msiexec': {1: 'apps/system-software-install'},
    'wordpad': {1: 'apps/ms-word', 2: 'mimes/application-vnd.ms-word', 3: 'mimes/text-richtext'},
    'winhlp32': {3840: 'apps/help-browser'}, 'hh': {101: 'apps/help-browser'}, 'winmine': {1: 'own/mine'},
    'regedit': {100: 'own/regedit', 132: 'places/folder-open', 133: FOLDER, 134: PC, 135: 'own/string', 136: 'own/binary'},
    'mmsys': {3010: 'devices/audio-speakers', 3012: 'devices/audio-card', 3013: 'devices/audio-card', 3014: 'devices/audio-input-microphone'},
    'sndvol': {2: 'devices/audio-speakers', 4: 'devices/audio-card'},
    'netcenter': {8: NET, 22: NET + ADD, 27: NET + ASK, 28: 'devices/network-card'},
}
TABLE['comctl32_v6'] = TABLE['comctl32']
