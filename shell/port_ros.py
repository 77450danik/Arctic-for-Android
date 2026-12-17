"""What ReactOS (with Arctic's patches) needs to run on ARM64. Run once on a fresh tree; may be run again."""
import sys
R = 'F:/projects/pixel6y-build/reactos/'
def once(path, old, new):
    s = open(R + path, encoding='latin-1', newline='').read(); nl = '\r\n' if '\r\n' in s else '\n'
    old, new = old.replace('\n', nl), new.replace('\n', nl)
    if new in s: return
    if s.count(old) != 1: sys.exit(f'{path}: {s.count(old)} matches of {old[:50]!r}')
    open(R + path, 'w', encoding='latin-1', newline='').write(s.replace(old, new)); print(path)
# the name of the side-by-side manifest the version 6 controls (Button, Edit, ListBox...) are registered under
once('dll/win32/comctl32/commctrl.c', '#define ARCH L"amd64"\n#else', '#define ARCH L"amd64"\n#elif defined __aarch64__\n#define ARCH L"arm64"\n#else')
# the jump from a window procedure to its object
once('sdk/lib/atl/atlwin.h', '#else\n#error ARCH not supported', '''#elif defined(_M_ARM64) || defined(_ARM64_)

#pragma pack(push,4)
struct thunkCode
{
    DWORD   m_ldr_x0;  /* ldr x0, m_this */
    DWORD   m_ldr_x16; /* ldr x16, m_proc */
    DWORD   m_br_x16;  /* br x16 */
    DWORD   m_pad;
    ULONG64 m_this;
    ULONG64 m_proc;

    void
    Init(WNDPROC proc, void *pThis)
    {
        m_ldr_x0 = 0x58000080;  /* pc + 16 */
        m_ldr_x16 = 0x580000B0; /* pc + 20 */
        m_br_x16 = 0xD61F0200;
        m_pad = 0xD503201F;     /* nop */
        m_this = (ULONG64)pThis;
        m_proc = (ULONG64)proc;
        FlushInstructionCache(GetCurrentProcess(), this, sizeof(thunkCode));
    }
};
#pragma pack(pop)

#else
#error ARCH not supported''')
# the phone has Settings and no Control Panel (settings/, installed as control.exe)
once('dll/win32/shell32/wine/shellord.c', '''    if (!commandLine)
        return FALSE;
    /* Arctic: as in Windows 7,''', '''    if (!commandLine)
        return FALSE;
    return ((INT_PTR)ShellExecuteW(parent, L"open", L"control.exe", commandLine, NULL, SW_SHOWNORMAL) > 32);
    /* Arctic: as in Windows 7,''')
D = 'dll/win32/shell32/folders/CDesktopFolder.cpp'
once(D, '''        _InsertMenuItemW(hpopup, 0, TRUE, IDC_PROPERTIES, MFT_STRING, MAKEINTRESOURCEW(IDS_PROPERTIES), MFS_ENABLED);
''', '''        /* the desktop's own two, as Windows 11 has them */
        BOOL bUkrainian = PRIMARYLANGID(GetUserDefaultLangID()) == LANG_UKRAINIAN;
        _InsertMenuItemW(hpopup, 0, TRUE, IDC_PROPERTIES, MFT_STRING, bUkrainian ?
            L"\\x041F\\x0430\\x0440\\x0430\\x043C\\x0435\\x0442\\x0440\\x0438 \\x0435\\x043A\\x0440\\x0430\\x043D\\x0430" : L"Display settings", MFS_ENABLED);
        _InsertMenuItemW(hpopup, 1, TRUE, IDC_PERSONALIZE, MFT_STRING, bUkrainian ?
            L"\\x041F\\x0435\\x0440\\x0441\\x043E\\x043D\\x0430\\x043B\\x0456\\x0437\\x0430\\x0446\\x0456\\x044F" : L"Personalize", MFS_ENABLED);
''')
once(D, '''    enum { IDC_PROPERTIES };
    if (uMsg == DFM_INVOKECOMMAND && wParam == (pdtobj ? DFM_CMD_PROPERTIES : IDC_PROPERTIES))''', '''    enum { IDC_PROPERTIES, IDC_PERSONALIZE };
    if (uMsg == DFM_INVOKECOMMAND && wParam == IDC_PERSONALIZE && !pdtobj)
        return SHELL_ExecuteControlPanelCPL(hwndOwner, L"personalization") ? S_OK : E_FAIL;
    if (uMsg == DFM_INVOKECOMMAND && wParam == (pdtobj ? DFM_CMD_PROPERTIES : IDC_PROPERTIES))''')
once(D, 'return SHELL_ExecuteControlPanelCPL(hwndOwner, L"desk.cpl") ? S_OK : E_FAIL; // Background',
     'return SHELL_ExecuteControlPanelCPL(hwndOwner, L"display") ? S_OK : E_FAIL; // Background')
# a shortcut with no item ID list, only the path (ci/mklnk.py of Arctic): its target is that path, as on Windows
once('dll/win32/shell32/CShellLink.cpp', '''    else
    {
        *buffer = 0;
    }

    /* If we have a FindData structure, initialize it */''', '''    else if (!m_pPidl && m_sPath)
    {
        lstrcpynW(buffer, m_sPath, _countof(buffer));
    }
    else
    {
        *buffer = 0;
    }

    /* If we have a FindData structure, initialize it */''')
# a shortcut by its path, as cmd's start gives it: its own menu knows how to open it, the registry has no command
once('dll/win32/shell32/shlexec.cpp', '''    fOldMask = sei->fMask;

    if (!(fOldMask & SEE_MASK_NOASYNC) && SHELL_InRunDllProcess())''', '''    fOldMask = sei->fMask;

    if (sei->lpFile && !(sei->fMask & (SEE_MASK_INVOKEIDLIST | SEE_MASK_CLASSNAME)))
    {
        WCHAR szFile[MAX_PATH];
        lstrcpynW(szFile, sei->lpFile, _countof(szFile));
        PathUnquoteSpacesW(szFile);
        if (!lstrcmpiW(PathFindExtensionW(szFile), L".lnk") && PathFileExistsW(szFile))
            sei->fMask |= SEE_MASK_INVOKEIDLIST;
    }

    if (!(fOldMask & SEE_MASK_NOASYNC) && SHELL_InRunDllProcess())''')
# the indent was kept before it was compared with the old one, so the buttons never moved: after a program closed, the
# pins of a centred taskbar stayed half a button to the left, under Task View
once('dll/win32/comctl32/toolbar.c', '''TOOLBAR_SetIndent (TOOLBAR_INFO *infoPtr, INT nIndent)
{
    infoPtr->nIndent = nIndent;

    TRACE''', '''TOOLBAR_SetIndent (TOOLBAR_INFO *infoPtr, INT nIndent)
{
    TRACE''')
# ... and they only move: measured anew, they lost the height explorer gave them
once('dll/win32/comctl32/toolbar.c', '''        infoPtr->nIndent = nIndent;
        TOOLBAR_CalcToolbar (infoPtr);''', '''        infoPtr->nIndent = nIndent;
        TOOLBAR_LayoutToolbar (infoPtr);''')
# the icons of Windows 11 where no other theme was chosen (icons/make.py); user32 of the overlay says the same
p = R + 'dll/win32/shell32/iconcache.cpp'; s = open(p, encoding='latin-1', newline='').read()
if 'L"We10X"' in s: open(p, 'w', encoding='latin-1', newline='').write(s.replace('L"We10X"', 'L"Win11"')); print('  ', p)
# "Ukrainian (Enhanced)", the one Windows gives to Ukrainian: the apostrophe and the hryvnia left of 1, AltGr+U is ghe with upturn
K = 'dll/keyboard/kbdur/kbdur.c'
once(K, "  {VK_OEM_3,     CAPLOK, {0x451, 0x401} },\n", "  {VK_OEM_3,     0, {'\\'', 0x20b4} },\n")
once(K, "  modifier_keys,\n  3,\n  { 0, 1, 2, 3 }\n", "  modifier_keys,\n  7,\n  { 0, 1, 2, 3, SHFT_INVALID, SHFT_INVALID, 4, 5 }\n")
once(K, "  { 'U',         CAPLOK,   {0x433, 0x413} },\n", "  /* U: key_to_chars_6mod */\n")
once(K, "  { 'U', CAPLOK,   {0x433, 0x413, 0x0491, 0x0490} },\n", "  /* U is in key_to_chars_6mod */\n")
once(K, "ROSDATA VK_TO_WCHARS1 keypad_numbers[] = {\n", """ROSDATA VK_TO_WCHARS6 key_to_chars_6mod[] = {
  /* Normal, Shifted, Ctrl, Ctrl-Shift, AltGr, AltGr-Shift */
  { 'U', CAPLOK | CAPLOKALTGR, {0x433, 0x413, WCH_NONE, WCH_NONE, 0x491, 0x490} },
  { 0, 0 }
};

ROSDATA VK_TO_WCHARS1 keypad_numbers[] = {
""")
once(K, "  vk_master(3,key_to_chars_3mod),\n  vk_master(4,key_to_chars_4mod),\n", "  vk_master(3,key_to_chars_3mod),\n  vk_master(4,key_to_chars_4mod),\n  vk_master(6,key_to_chars_6mod),\n")
once(K, "  MAKELONG(0, 1), /* Version 1.0 */", "  MAKELONG(KLLF_ALTGR, 1), /* Version 1.0 */")
# explorer.exe file: the file is opened, as a double click does (installers start their program so); an address goes to its program
once('base/shell/explorer/explorer.cpp', """    if (SHExplorerParseCmdLine(&parseResults))
        b = SHCreateFromDesktop(&parseResults);
""", """    if (SHExplorerParseCmdLine(&parseResults))
    {
        SHELLEXECUTEINFOW info = { sizeof(info), SEE_MASK_NOASYNC };
        SHFILEINFOW item = { 0 };

        info.nShow = SW_SHOWNORMAL;
        if (parseResults.pidlPath && (parseResults.dwFlags & SH_EXPLORER_CMDLINE_FLAG_IDLIST) &&
            !(parseResults.dwFlags & SH_EXPLORER_CMDLINE_FLAG_SELECT) &&
            SHGetFileInfoW((LPCWSTR)parseResults.pidlPath, 0, &item, sizeof(item), SHGFI_PIDL | SHGFI_ATTRIBUTES) &&
            !(item.dwAttributes & SFGAO_FOLDER))
        {
            info.fMask |= SEE_MASK_INVOKEIDLIST;
            info.lpIDList = parseResults.pidlPath;
        }
        else if (parseResults.strPath && PathIsURLW(parseResults.strPath) && _wcsnicmp(parseResults.strPath, L"shell:", 6))
        {
            info.lpFile = parseResults.strPath;
        }

        if (info.lpIDList || info.lpFile)
        {
            CoInitialize(NULL);
            b = ShellExecuteExW(&info);
            CoUninitialize();
        }
        else
            b = SHCreateFromDesktop(&parseResults);
    }
""")
# the taskbar asks again for an icon that did not come: a busy window answers later
T = 'base/shell/explorer/taskswnd.cpp'
once(T, """    VOID SetTaskIcon(IN OUT PTASK_ITEM TaskItem, IN HICON icon)
    {
""", """    VOID RetryIcons()
    {
        if (m_nIconRetries < ICON_RETRY_MAX_COUNT)
        {
            m_nIconRetries++;
            SetTimer(TIMER_ID_ICON_RETRY, ICON_RETRY_INTERVAL, NULL);
        }
    }

    VOID SetTaskIcon(IN OUT PTASK_ITEM TaskItem, IN HICON icon)
    {
""")
once(T, """#undef GET_ICON

        /* If we failed""", """#undef GET_ICON
        if (!bAlive)
            RetryIcons(); /* the class has a common icon at best */

        /* If we failed""")
once(T, """            GET_ICON(g_TaskbarSettings.bSmallIcons ? ICON_BIG : ICON_SMALL2);
""", """            bAlive = GET_ICON(g_TaskbarSettings.bSmallIcons ? ICON_BIG : ICON_SMALL2);
""")
once(T, """PinIcon(TaskItem->Group) : GetWndIcon(TaskItem->hWnd);
        if (!icon)
            icon = static_cast<HICON>(LoadImageW(NULL, MAKEINTRESOURCEW(OIC_SAMPLE), IMAGE_ICON, 0, 0, LR_SHARED | LR_DEFAULTSIZE));
""", """PinIcon(TaskItem->Group) : GetWndIcon(TaskItem->hWnd);
        /* SetTaskIcon has the default one */
""")
once(T, """        icon = GetWndIcon(TaskItem->hWnd);
        if (!icon)
            icon = static_cast<HICON>(LoadImageW(NULL, MAKEINTRESOURCEW(OIC_SAMPLE), IMAGE_ICON, 0, 0, LR_SHARED | LR_DEFAULTSIZE));
""", """        icon = GetWndIcon(TaskItem->hWnd);
        /* SetTaskIcon has the default one */
""")
# one buffer for all watched folders lost events that came together
W = 'dll/win32/shell32/shelldesktop/CDirectoryWatcher'
once(W + '.h', "    OVERLAPPED m_overlapped;\n", "    OVERLAPPED m_overlapped;\n    DWORD m_buffer[0x400];\n")
p = R + W + '.cpp'; s = open(p, encoding='latin-1', newline='').read()
if '(s_buffer)' in s:
    s = s.replace('static BYTE s_buffer[BUFFER_SIZE];', '// (each watcher has its own)').replace('#define BUFFER_SIZE 0x1000', '').replace('s_buffer', 'm_buffer')
    open(p, 'w', encoding='latin-1', newline='').write(s); print('  ', p)
once('dll/win32/shell32/CDefView.cpp', """        case SHCNE_FREESPACE:
            UpdateStatusbar();
            break;
    }

    SHChangeNotification_Unlock(hLock);
""", """        case SHCNE_FREESPACE:
            UpdateStatusbar();
            break;
    }
    if (lEvent & (SHCNE_MKDIR | SHCNE_CREATE | SHCNE_RMDIR | SHCNE_DELETE))
        UpdateStatusbar();

    SHChangeNotification_Unlock(hLock);
""")
# a window of Explorer opened by the shell itself (the taskbar, Start, a folder on the desktop): in this process, on a thread. Windows starts
# another explorer.exe, which only asks the first one for the window; here that program alone takes half a second to come up
P = 'dll/win32/browseui/parsecmdline.cpp'
once(P, '''// Returns FALSE, TRUE or an address.
extern "C"
UINT_PTR
WINAPI
SHExplorerParseCmdLine(_Out_ PEXPLORER_CMDLINE_PARSE_RESULTS pInfo)
{''', '''// Returns FALSE, TRUE or an address.
static UINT_PTR _ParseArguments(PCWSTR strFieldArray, _Out_ PEXPLORER_CMDLINE_PARSE_RESULTS pInfo);

extern "C"
UINT_PTR
WINAPI
SHExplorerParseCmdLine(_Out_ PEXPLORER_CMDLINE_PARSE_RESULTS pInfo)
{
    return _ParseArguments(PathGetArgsW(GetCommandLineW()), pInfo);
}

/* as StartWithCommandLine of explorer.exe */
static DWORD WINAPI _OpenThread(void *pParam)
{
    PWSTR pszArguments = (PWSTR)pParam;
    EXPLORER_CMDLINE_PARSE_RESULTS results = { 0 };
    HRESULT hrInit = CoInitialize(NULL);

    if (_ParseArguments(pszArguments, &results))
    {
        SHELLEXECUTEINFOW info = { sizeof(info), SEE_MASK_NOASYNC };
        SHFILEINFOW item = { 0 };

        info.nShow = SW_SHOWNORMAL;
        if (results.pidlPath && (results.dwFlags & SH_EXPLORER_CMDLINE_FLAG_IDLIST) &&
            !(results.dwFlags & SH_EXPLORER_CMDLINE_FLAG_SELECT) &&
            SHGetFileInfoW((LPCWSTR)results.pidlPath, 0, &item, sizeof(item), SHGFI_PIDL | SHGFI_ATTRIBUTES) &&
            !(item.dwAttributes & SFGAO_FOLDER))
        {
            info.fMask |= SEE_MASK_INVOKEIDLIST;
            info.lpIDList = results.pidlPath;
        }
        else if (results.strPath && PathIsURLW(results.strPath) && _wcsnicmp(results.strPath, L"shell:", 6))
        {
            info.lpFile = results.strPath;
        }

        if (info.lpIDList || info.lpFile)
            ShellExecuteExW(&info);
        else
            SHCreateFromDesktop(&results);
    }
    if (results.strPath)
        SHFree(results.strPath);
    ILFree(results.pidlPath);
    ILFree(results.pidlRoot);
    LocalFree(pszArguments);
    if (SUCCEEDED(hrInit))
        CoUninitialize();
    return 0;
}

extern "C"
BOOL
WINAPI
ArcticOpenCommandLine(_In_ PCWSTR pszArguments)
{
    PWSTR pszCopy = StrDupW(pszArguments ? pszArguments : L"");

    if (!pszCopy)
        return FALSE;
    if (SHCreateThread(_OpenThread, pszCopy, CTF_PROCESS_REF, NULL))
        return TRUE;
    LocalFree(pszCopy);
    return FALSE;
}

static UINT_PTR _ParseArguments(PCWSTR strFieldArray, _Out_ PEXPLORER_CMDLINE_PARSE_RESULTS pInfo)
{''')
once(P, '''    WCHAR   strDir[MAX_PATH];

    PCWSTR strCmdLine = GetCommandLineW();
    PCWSTR strFieldArray = PathGetArgsW(strCmdLine);

    if''', '''    WCHAR   strDir[MAX_PATH];

    if''')
once('dll/win32/browseui/browseui.spec', '@ stdcall -private DllCanUnloadNow()\n', '@ stdcall ArcticOpenCommandLine(wstr)\n@ stdcall -private DllCanUnloadNow()\n')
X = 'dll/win32/shell32/shlexec.cpp'
once(X, '''static UINT_PTR SHELL_ExecuteW(const WCHAR *lpCmd, WCHAR *env, BOOL shWait,
                               const SHELLEXECUTEINFOW *psei, LPSHELLEXECUTEINFOW psei_out)
{''', '''extern "C" BOOL WINAPI ArcticOpenCommandLine(_In_ PCWSTR pszArguments); /* browseui */

/* explorer.exe started by the shell: the window opens right here */
static BOOL SHELL_OpenHere(LPCWSTR lpCmd, const SHELLEXECUTEINFOW *psei)
{
    WCHAR szProgram[MAX_PATH], szWindows[MAX_PATH];
    LPCWSTR pszArguments = PathGetArgsW(lpCmd);
    DWORD dwProcessId = 0;

    if (psei->lpVerb && (!StrCmpIW(L"runas", psei->lpVerb) || !StrCmpIW(L"runasuser", psei->lpVerb)))
        return FALSE;
    lstrcpynW(szProgram, lpCmd, _countof(szProgram));
    PathRemoveArgsW(szProgram);
    PathUnquoteSpacesW(szProgram);
    if (StrCmpIW(PathFindFileNameW(szProgram), L"explorer.exe"))
        return FALSE;
    GetWindowsDirectoryW(szWindows, _countof(szWindows));
    PathAppendW(szWindows, L"explorer.exe");
    if (PathFindFileNameW(szProgram) != szProgram && StrCmpIW(szProgram, szWindows))
        return FALSE;
    if (StrStrIW(pszArguments, L"/separate") || StrStrIW(pszArguments, L"-embedding"))
        return FALSE;
    GetWindowThreadProcessId(GetShellWindow(), &dwProcessId);
    return dwProcessId == GetCurrentProcessId() && ArcticOpenCommandLine(pszArguments);
}

static UINT_PTR SHELL_ExecuteW(const WCHAR *lpCmd, WCHAR *env, BOOL shWait,
                               const SHELLEXECUTEINFOW *psei, LPSHELLEXECUTEINFOW psei_out)
{''')
once(X, '''    TRACE("Execute %s from directory %s\\n", debugstr_w(lpCmd), debugstr_w(psei->lpDirectory));
''', '''    TRACE("Execute %s from directory %s\\n", debugstr_w(lpCmd), debugstr_w(psei->lpDirectory));

    if (SHELL_OpenHere(lpCmd, psei))
    {
        psei_out->hInstApp = (HINSTANCE)33;
        return 33;
    }
''')
