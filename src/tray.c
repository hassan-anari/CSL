/*
 * LangSwitch: notification area icon and startup registration.
 *
 *  - Shell_NotifyIconW with NOTIFYICON_VERSION_4. main.c re-adds the icon when
 *    Explorer broadcasts "TaskbarCreated" after a restart.
 *  - The menu holds only Show / Hide, Start with Windows and Exit.
 *  - Start with Windows: a quoted command line in HKCU\...\CurrentVersion\Run,
 *    written only when the user ticks it and deleted when they untick it. No
 *    service, no scheduled task, no elevation.
 */
#include "ls_win.h"

#include <shellapi.h>
#include <string.h>

/* Identified by window and uID rather than a GUID, so a moved portable exe keeps working. */
static void ls__nid(NOTIFYICONDATAW *nid, HWND owner) {
    memset(nid, 0, sizeof *nid);
    nid->cbSize = sizeof *nid;
    nid->hWnd = owner;
    nid->uID = 1;
}

bool ls_tray_add(HWND owner, HICON icon) {
    NOTIFYICONDATAW nid;
    ls__nid(&nid, owner);
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = LS_WM_TRAY;
    nid.hIcon = icon;
    wcscpy(nid.szTip, L"LangSwitch");
    if (!Shell_NotifyIconW(NIM_ADD, &nid)) {
        /* already there (e.g. a second TaskbarCreated): update it instead */
        if (!Shell_NotifyIconW(NIM_MODIFY, &nid)) return false;
    }
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
    return true;
}

void ls_tray_remove(HWND owner) {
    NOTIFYICONDATAW nid;
    ls__nid(&nid, owner);
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

int ls_tray_menu(HWND owner, bool overlay_visible, bool startup_enabled) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return 0;
    AppendMenuW(menu, MF_STRING, LS_CMD_TOGGLE, overlay_visible ? L"Hide" : L"Show");
    AppendMenuW(menu, MF_STRING | (startup_enabled ? MF_CHECKED : 0), LS_CMD_STARTUP, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, LS_CMD_EXIT, L"Exit");
    POINT pt;
    GetCursorPos(&pt);
    /* Required by TrackPopupMenu for notification-area menus so the menu closes
     * when the user clicks elsewhere. Only the hidden tray window is affected. */
    SetForegroundWindow(owner);
    UINT flags = TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON;
    flags |= GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    int cmd = (int)TrackPopupMenuEx(menu, flags, pt.x, pt.y, owner, NULL);
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);
    return cmd;
}

/* ---- startup ---- */

static bool ls__exe_command(wchar_t *out, size_t cap) {
    wchar_t path[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(NULL, path, (DWORD)(sizeof path / sizeof path[0]));
    if (n == 0 || n >= sizeof path / sizeof path[0]) return false;
    return ls_startup_command(path, out, cap);
}

bool ls_startup_enabled_named(const wchar_t *value_name) {
    wchar_t want[MAX_PATH * 4 + 3], have[MAX_PATH * 4 + 3];
    if (!ls__exe_command(want, sizeof want / sizeof want[0])) return false;
    DWORD bytes = sizeof have;
    if (RegGetValueW(HKEY_CURRENT_USER, LS_RUN_KEY, value_name, RRF_RT_REG_SZ, NULL, have, &bytes) != ERROR_SUCCESS)
        return false;
    return _wcsicmp(want, have) == 0;
}

bool ls_startup_set_named(const wchar_t *value_name, bool enable) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, LS_RUN_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL) != ERROR_SUCCESS)
        return false;
    LSTATUS rc;
    if (enable) {
        wchar_t cmd[MAX_PATH * 4 + 3];
        if (!ls__exe_command(cmd, sizeof cmd / sizeof cmd[0])) { RegCloseKey(key); return false; }
        rc = RegSetValueExW(key, value_name, 0, REG_SZ, (const BYTE *)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(key, value_name);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

bool ls_startup_enabled(void) { return ls_startup_enabled_named(LS_RUN_VALUE); }
bool ls_startup_set(bool enable) { return ls_startup_set_named(LS_RUN_VALUE, enable); }
