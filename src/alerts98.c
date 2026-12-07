/* TAK98 - alerts and sounds: which events make a sound, and which sound (Windows beep or your own WAV) */
#include "takxp.h"

static const char *const NAMES[A_COUNT] = {
    "New TAK user on the map", "Chat message", "Emergency alert (911, In Contact, Ring The Bell)",
    "Geofence: someone entered or left", "Arrived at the navigation point", "Someone sent you a data package"
};
static const UINT DEFBEEP[A_COUNT] = { MB_ICONASTERISK, MB_OK, MB_ICONHAND, MB_ICONHAND, MB_ICONASTERISK, MB_ICONQUESTION };

/* WINMM is loaded only when a WAV is played, so TAK98 still starts without it */
static int play_wav(const char *path)
{
    typedef BOOL (WINAPI *SNDPLAY)(LPCSTR, UINT);
    static SNDPLAY fn;
    static int tried;
    if (!tried) {
        HMODULE w = LoadLibraryA("WINMM.DLL");
        tried = 1;
        if (w) fn = (SNDPLAY)GetProcAddress(w, "sndPlaySoundA");
    }
    if (!fn || GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return 0;
    return fn(path, 0x0001 /*SND_ASYNC*/ | 0x0002 /*SND_NODEFAULT*/) ? 1 : 0;
}

static void play(int k, const char *wav)
{
    if (wav[0] && play_wav(wav)) return;
    MessageBeep(DEFBEEP[k]);
}

void alert_sound(int k)
{
    if (k < 0 || k >= A_COUNT || !cfg.sounds || !cfg.snd[k]) return;
    play(k, cfg.wav[k]);
}

/* dialog: one row per alert: [x] name, WAV file, Browse, Test */
#define ROW_ID(k, part) (IDC_AL_FIRST + (k) * 4 + (part))     /* part 0 check, 1 file, 2 browse, 3 test */

static BOOL CALLBACK AlertsProc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    int k;
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        for (k = 0; k < A_COUNT; k++) {
            SetDlgItemTextA(d, ROW_ID(k, 0), NAMES[k]);
            CheckDlgButton(d, ROW_ID(k, 0), cfg.snd[k] ? BST_CHECKED : BST_UNCHECKED);
            SetDlgItemTextA(d, ROW_ID(k, 1), cfg.wav[k]);
        }
        CheckDlgButton(d, IDC_AL_REPEAT, cfg.alertRepeat ? BST_CHECKED : BST_UNCHECKED);
        SendDlgItemMessageA(d, IDC_AL_FENCEWHO, CB_ADDSTRING, 0, (LPARAM)"TAK users only");
        SendDlgItemMessageA(d, IDC_AL_FENCEWHO, CB_ADDSTRING, 0, (LPARAM)"Users and map items");
        SendDlgItemMessageA(d, IDC_AL_FENCEWHO, CB_SETCURSEL, cfg.fenceAll ? 1 : 0, 0);
        if (!cfg.sounds) SetDlgItemTextA(d, IDC_AL_NOTE, "All sounds are off (Settings > Sounds). Ticks here apply when they are on.");
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id >= IDC_AL_FIRST && id < IDC_AL_FIRST + A_COUNT * 4) {
            int row = (id - IDC_AL_FIRST) / 4, part = (id - IDC_AL_FIRST) % 4;
            char f[MAX_PATH];
            GetDlgItemTextA(d, ROW_ID(row, 1), f, sizeof f);
            if (part == 2) {
                if (browse(d, "Sounds (*.wav)\0*.wav\0All files\0*.*\0", f, sizeof f)) SetDlgItemTextA(d, ROW_ID(row, 1), f);
                return TRUE;
            }
            if (part == 3) {
                if (f[0] && !play_wav(f)) MessageBoxA(d, "Could not play that file. Use a .WAV file.", APP_NAME, MB_ICONEXCLAMATION);
                else if (!f[0]) MessageBeep(DEFBEEP[row]);
                return TRUE;
            }
            break;
        }
        if (id == IDOK) {
            for (k = 0; k < A_COUNT; k++) {
                cfg.snd[k] = IsDlgButtonChecked(d, ROW_ID(k, 0)) == BST_CHECKED;
                GetDlgItemTextA(d, ROW_ID(k, 1), cfg.wav[k], sizeof cfg.wav[k]);
            }
            cfg.alertRepeat = IsDlgButtonChecked(d, IDC_AL_REPEAT) == BST_CHECKED;
            cfg.fenceAll = (int)SendDlgItemMessageA(d, IDC_AL_FENCEWHO, CB_GETCURSEL, 0, 0) == 1;
            EndDialog(d, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) { EndDialog(d, IDCANCEL); return TRUE; }
        break; }
    }
    return FALSE;
}

int alerts_dialog(HWND owner)
{
    return DialogBoxA(hInst, MAKEINTRESOURCEA(IDD_ALERTS), owner, (DLGPROC)AlertsProc) == IDOK;
}
