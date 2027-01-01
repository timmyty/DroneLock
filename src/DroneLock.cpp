// DroneLock (Freecam, Follow Drone, Camera Lock): a native mod for VODKA (GTA VI Xbox Series build 1.0.2.1).
//
// How it works
//   The title hands every finished camera frame to one function, the camera
//   publisher (title+0xF51CB0), from a single call site (title+0xC6CB20).
//   VODKA's first-person FOV hook uses the same handoff. The frame it receives
//   (RCX) is a RAGE camera frame:
//       +0x00 right   +0x10 forward   +0x20 up   (rotation rows, xyz + w)
//       +0x30 position                         (xyz + w)
//       +0x50 vertical FOV in degrees (the title accepts 1..130)
//   This mod detours the publisher's entry. While freecam is on it replaces the
//   position with its own (moved by your keys), optionally freezes and rolls the
//   rotation, and scales the FOV. Rotation otherwise comes from the game's own
//   camera, so mouse look in Photo Mode keeps working through VODKA.
//   Because it acts on the final frame, the Photo Mode distance limit doesn't
//   apply, and it works outside Photo Mode too.
//
// Safety
//   The image is identified by VODKA's module name for this build, and the
//   18 entry bytes are compared before anything is written. Any mismatch:
//   nothing is patched and the reason is written to DroneLock.log.

#include <windows.h>
#include <Xinput.h>
#include <stdlib.h>
#include <wchar.h>
#include "vise-shim.h"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <cstdlib>
#include <atomic>
#include <initializer_list>

// Optional hook for another mod that opens a shower view. Unused unless a mod calls it.
// The publisher owns all camera state; the script only publishes a session timestamp.
static std::atomic<ULONGLONG> showerStart{0};
extern "C" __declspec(dllexport) void ShowerCamera(BOOL active) {
    showerStart.store(active?GetTickCount64():0);
}

namespace {

// ---- build pins ----------------------------------------------------------
const wchar_t* kModule = L"larp-image-b99f876b74d4a77f.dll";  // BLAKE3 b99f876b... = 1.0.2.1
const uintptr_t kPublisher = 0xF51CB0;
// push rsi; push rdi; sub rsp,0F8h; vmovaps [rsp+0E0h],xmm15
const uint8_t kEntry[18] = {0x56, 0x57, 0x48, 0x81, 0xEC, 0xF8, 0x00, 0x00, 0x00,
                            0xC5, 0x78, 0x29, 0xBC, 0x24, 0xE0, 0x00, 0x00, 0x00};

std::atomic<uintptr_t> g_title{0};
uintptr_t titleBase() { auto t=g_title.load(); return t?t:(uintptr_t)GetModuleHandleW(kModule); }

struct Vec4 { float x, y, z, w; };
struct CamFrame {
    Vec4 right;    // 0x00
    Vec4 fwd;      // 0x10
    Vec4 up;       // 0x20
    Vec4 pos;      // 0x30
    Vec4 unk40;    // 0x40
    float fov;     // 0x50
};
static_assert(offsetof(CamFrame, pos) == 0x30, "layout");
static_assert(offsetof(CamFrame, fov) == 0x50, "layout");

// ---- settings (DroneLock.ini beside the mod) --------------------------------
// Each action takes up to four keys. The mouse wheel counts as two keys of our own.
constexpr int kWheelUp=0x100,kWheelDown=0x101;
struct Bind {
    int vk[4]{};
    bool has(int k) const { for(int v:vk) if(v&&v==k) return true; return false; }
    bool any() const { return vk[0]!=0; }
};
struct Keys {
    Bind toggle,freeze,pause,fwd,back,left,right,up,down,fast,slow,speedUp,speedDown,
         rollLeft,rollRight,reset,zoomIn,zoomOut;
} g_keys;
struct Action { const wchar_t* name; Bind Keys::*bind; const char* standard; const char* before; };
// "before" is the only key 1.1.1 and older wrote. A line still set to it gets the new pair once.
const Action kActions[]={
    {L"Toggle",&Keys::toggle,"F3","F3"},{L"FreezeRotation",&Keys::freeze,"Slash","0xBF"},
    {L"PauseToggle",&Keys::pause,"F2","F2"},
    {L"Forward",&Keys::fwd,"W, Num8","Num8"},{L"Back",&Keys::back,"S, Num5","Num5"},
    {L"Left",&Keys::left,"A, Num4","Num4"},{L"Right",&Keys::right,"D, Num6","Num6"},
    {L"Up",&Keys::up,"E, Num9","Num9"},{L"Down",&Keys::down,"Q, Num7","Num7"},
    {L"Fast",&Keys::fast,"Shift, Num0","Num0"},{L"Slow",&Keys::slow,"Ctrl, NumDecimal","NumDecimal"},
    {L"SpeedUp",&Keys::speedUp,"WheelUp, NumAdd","NumAdd"},
    {L"SpeedDown",&Keys::speedDown,"WheelDown, NumSubtract","NumSubtract"},
    {L"RollLeft",&Keys::rollLeft,"Z, Num1","Num1"},{L"RollRight",&Keys::rollRight,"C, Num3","Num3"},
    {L"ResetRollAndZoom",&Keys::reset,"X, Num2","Num2"},
    {L"ZoomIn",&Keys::zoomIn,"R, NumMultiply","NumMultiply"},
    {L"ZoomOut",&Keys::zoomOut,"F, NumDivide","NumDivide"},
};

float g_speed = 8.0f;        // metres per second
float g_fastMul = 6.0f, g_slowMul = 0.15f;
float g_rollRate = 45.0f;    // degrees per second
float g_zoomRate = 1.6f;     // FOV factor per second
bool g_invertStrafe = false;
bool g_worldVertical = true; // up/down along world Z (true) or camera up (false)
bool g_mouseLook = true;     // freecam turns with the mouse itself (full 360)
float g_mouseSens = 0.08f;   // degrees per mouse count
bool g_invertMouseY = false;
bool g_pauseTime = true;     // stop the world while freecam is on
float g_pauseScale = 0.0f;   // time scale while paused (0 = frozen)
// drone-style flight, after the idea in Viper's Photo & Screenshot FreeCam
// (own implementation): movement, roll and zoom ease in and coast to a stop.
bool g_drone = true;         // 0 = direct (stops instantly)
float g_accel = 8.0f;        // how fast speed builds while a key is held (per second)
float g_damping = 4.5f;      // how fast it coasts to a stop after release (per second)
float g_lookSmooth = 0.0f;   // 0 = mouse turns instantly; 0.5 = slightly smoothed
float g_exitBlendMs = 450.f; // F3 off glides back to the game camera

wchar_t g_dir[MAX_PATH];
FILE* g_log = nullptr;

void logf(const char* fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    va_list a; va_start(a, fmt); vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}

struct KeyName { const char* name; int vk; };
// Compared without case, spaces, underscores or a leading VK_.
const KeyName kNames[] = {
    {"Insert",VK_INSERT},{"Ins",VK_INSERT},{"Delete",VK_DELETE},{"Del",VK_DELETE},{"Home",VK_HOME},{"End",VK_END},
    {"PageUp",VK_PRIOR},{"PgUp",VK_PRIOR},{"PageDown",VK_NEXT},{"PgDn",VK_NEXT},
    {"Up",VK_UP},{"Down",VK_DOWN},{"Left",VK_LEFT},{"Right",VK_RIGHT},
    {"ArrowUp",VK_UP},{"ArrowDown",VK_DOWN},{"ArrowLeft",VK_LEFT},{"ArrowRight",VK_RIGHT},
    {"UpArrow",VK_UP},{"DownArrow",VK_DOWN},{"LeftArrow",VK_LEFT},{"RightArrow",VK_RIGHT},
    {"Space",VK_SPACE},{"Spacebar",VK_SPACE},{"Enter",VK_RETURN},{"Return",VK_RETURN},
    {"Escape",VK_ESCAPE},{"Esc",VK_ESCAPE},{"Backspace",VK_BACK},{"Tab",VK_TAB},{"CapsLock",VK_CAPITAL},
    {"Shift",VK_SHIFT},{"LShift",VK_LSHIFT},{"LeftShift",VK_LSHIFT},{"RShift",VK_RSHIFT},{"RightShift",VK_RSHIFT},
    {"Ctrl",VK_CONTROL},{"Control",VK_CONTROL},{"LCtrl",VK_LCONTROL},{"LeftCtrl",VK_LCONTROL},{"LControl",VK_LCONTROL},
    {"RCtrl",VK_RCONTROL},{"RightCtrl",VK_RCONTROL},{"RControl",VK_RCONTROL},
    {"Alt",VK_MENU},{"Menu",VK_MENU},{"LAlt",VK_LMENU},{"LeftAlt",VK_LMENU},{"LMenu",VK_LMENU},
    {"RAlt",VK_RMENU},{"RightAlt",VK_RMENU},{"RMenu",VK_RMENU},
    {"NumDecimal",VK_DECIMAL},{"NumDot",VK_DECIMAL},{"NumPeriod",VK_DECIMAL},{"NumDel",VK_DECIMAL},{"Num.",VK_DECIMAL},{"Decimal",VK_DECIMAL},
    {"NumAdd",VK_ADD},{"NumPlus",VK_ADD},{"Num+",VK_ADD},{"Add",VK_ADD},
    {"NumSubtract",VK_SUBTRACT},{"NumMinus",VK_SUBTRACT},{"Num-",VK_SUBTRACT},{"Subtract",VK_SUBTRACT},
    {"NumMultiply",VK_MULTIPLY},{"Num*",VK_MULTIPLY},{"Multiply",VK_MULTIPLY},
    {"NumDivide",VK_DIVIDE},{"NumSlash",VK_DIVIDE},{"Num/",VK_DIVIDE},{"Divide",VK_DIVIDE},
    {"Mouse1",VK_LBUTTON},{"LMB",VK_LBUTTON},{"LeftMouse",VK_LBUTTON},{"LButton",VK_LBUTTON},
    {"Mouse2",VK_RBUTTON},{"RMB",VK_RBUTTON},{"RightMouse",VK_RBUTTON},{"RButton",VK_RBUTTON},
    {"Mouse3",VK_MBUTTON},{"MMB",VK_MBUTTON},{"MiddleMouse",VK_MBUTTON},{"MButton",VK_MBUTTON},
    {"Mouse4",VK_XBUTTON1},{"XButton1",VK_XBUTTON1},{"Mouse5",VK_XBUTTON2},{"XButton2",VK_XBUTTON2},
    {"WheelUp",kWheelUp},{"ScrollUp",kWheelUp},{"MouseWheelUp",kWheelUp},
    {"WheelDown",kWheelDown},{"ScrollDown",kWheelDown},{"MouseWheelDown",kWheelDown},
    {"Slash",VK_OEM_2},{"/",VK_OEM_2},{"Period",VK_OEM_PERIOD},{".",VK_OEM_PERIOD},{"Comma",VK_OEM_COMMA},
    {"Minus",VK_OEM_MINUS},{"-",VK_OEM_MINUS},{"Equals",VK_OEM_PLUS},{"=",VK_OEM_PLUS},{"Plus",VK_OEM_PLUS},{"+",VK_OEM_PLUS},
    {"Semicolon",VK_OEM_1},{"Quote",VK_OEM_7},{"'",VK_OEM_7},{"LeftBracket",VK_OEM_4},{"[",VK_OEM_4},
    {"RightBracket",VK_OEM_6},{"]",VK_OEM_6},{"Backslash",VK_OEM_5},{"\\",VK_OEM_5},{"Tilde",VK_OEM_3},{"Grave",VK_OEM_3},{"`",VK_OEM_3},
};
// One key name, already without spaces. 0 = not a key name.
int parseKey(const char* s) {
    if (!_strnicmp(s,"VK_",3)) s+=3;
    char c[48];int n=0;
    for(;*s&&n<47;++s) if(*s!=' '&&*s!='\t'&&(*s!='_'||!s[1])) c[n++]=*s;
    c[n]=0;
    if(!n) return 0;
    if(!_strnicmp(c,"Numpad",6)) memmove(c+3,c+6,strlen(c+6)+1);   // Numpad8 = Num8
    for (auto& k : kNames) if (_stricmp(k.name, c) == 0) return k.vk;
    if (!c[1]) {
        if(c[0]>='a'&&c[0]<='z') return c[0]-32;
        if((c[0]>='A'&&c[0]<='Z')||(c[0]>='0'&&c[0]<='9')) return c[0];
        return 0;
    }
    char* end=nullptr;
    if(c[0]=='0'&&(c[1]=='x'||c[1]=='X')){long v=strtol(c,&end,16);return !*end&&v>0&&v<0xFF?(int)v:0;}
    if((c[0]|32)=='f'){long v=strtol(c+1,&end,10);return !*end&&v>=1&&v<=24?VK_F1+(int)v-1:0;}
    if(!_strnicmp(c,"Num",3)&&c[3]>='0'&&c[3]<='9'&&!c[4]) return VK_NUMPAD0+c[3]-'0';
    return 0;
}
// "W, Num8 ; my note". False when a name is unknown (it goes to bad); None leaves the action without a key.
bool parseBind(const char* text, Bind& out, char* bad, size_t badSize) {
    char line[160];snprintf(line,sizeof line,"%s",text);
    if(char* note=strpbrk(line,";#")) *note=0;
    Bind b;int n=0;bool none=false,seen=false;
    for(char* part=strtok(line,",|");part;part=strtok(nullptr,",|")) {
        while(*part==' '||*part=='\t'||*part=='"') ++part;
        for(size_t k=strlen(part);k&&(part[k-1]==' '||part[k-1]=='\t'||part[k-1]=='"');) part[--k]=0;
        if(!*part) continue;
        seen=true;
        if(!_stricmp(part,"None")) {none=true;continue;}
        int vk=parseKey(part);
        if(!vk) {snprintf(bad,badSize,"%s",part);return false;}
        if(n<4) b.vk[n++]=vk;
    }
    if(!seen||(!n&&!none)) {snprintf(bad,badSize,"(empty)");return false;}
    out=b;return true;
}

const char kDefaultIni[] =
    "; DroneLock settings. Save this file while playing: changes work within a second.\n"
    "; DroneLock.log beside it lists the keys in use and any name it did not understand.\n"
    ";\n"
    "; Up to four keys per action, separated by commas. None = no key.\n"
    "; A-Z, 0-9, F1-F24, Num0-Num9, NumAdd, NumSubtract, NumMultiply, NumDivide, NumDecimal,\n"
    "; Up, Down, Left, Right, Insert, Delete, Home, End, PageUp, PageDown, Space, Enter, Tab,\n"
    "; CapsLock, Backspace, Shift, Ctrl, Alt (LShift, RCtrl... for one side), Mouse1-Mouse5,\n"
    "; WheelUp, WheelDown, Slash, Comma, Period, Minus, Equals, or a key code such as 0xBF.\n"
    "; The numpad keys need Num Lock on.\n"
    "[Keys]\n"
    "Toggle = F3\n; hold the camera angle\nFreezeRotation = Slash\n; while freecam is on: time stopped / running\nPauseToggle = F2\n"
    "Forward = W, Num8\nBack = S, Num5\nLeft = A, Num4\nRight = D, Num6\nUp = E, Num9\nDown = Q, Num7\n"
    "; while held\nFast = Shift, Num0\nSlow = Ctrl, NumDecimal\n"
    "SpeedUp = WheelUp, NumAdd\nSpeedDown = WheelDown, NumSubtract\n"
    "RollLeft = Z, Num1\nRollRight = C, Num3\nResetRollAndZoom = X, Num2\n"
    "ZoomIn = R, NumMultiply\nZoomOut = F, NumDivide\n"
    "; set by the mod, leave it\nLayout = 2\n"
    "[Tuning]\n"
    "; metres per second\nSpeed = 8\nFastMultiplier = 6\nSlowMultiplier = 0.15\n"
    "RollDegreesPerSecond = 45\nZoomRate = 1.6\n"
    "; 1 if Left/Right move the wrong way\nInvertStrafe = 0\n"
    "; 1 = Up/Down follow world height, 0 = follow the camera's up\nWorldVertical = 1\n"
    "; 1 = freecam reads the mouse itself: unlimited 360 turning.\n"
    "; 0 = follow the game camera's rotation (has the game's limits)\nMouseLook = 1\n"
    "; degrees turned per mouse count\nMouseSensitivity = 0.08\nInvertMouseY = 0\n"
    "; 1 = time stops while freecam is on (F2 changes it while flying)\nPauseTime = 1\n"
    "; time scale while paused: 0 = frozen, 0.1 = very slow motion\nPauseTimeScale = 0\n"
    "; 1 = drone flight: speed builds up and coasts to a stop. 0 = stops instantly\nDroneFlight = 1\n"
    "Acceleration = 8\nDamping = 4.5\n"
    "; 0 = mouse turns instantly, up to 0.9 = smoother turning\nLookSmoothing = 0\n"
    "; milliseconds F3-off takes to glide back to the game camera (0 = cut)\nExitBlendMs = 450\n"
    "[Prompts]\n"
    "; percent of the screen: right edge and lowest row of the Follow Drone prompts.\n"
    "; Read again each time D-pad Down is pressed, so it can be tuned while playing\n"
    "RightPercent = 97.5\nBottomPercent = 83.5\n"
    "[Controller]\n"
    "; button that starts Follow Drone while D-pad Down is held: R3, X or Y.\n"
    "; X is also a camera button of the game there. With R3 or Y the game keeps it.\n"
    "; Read again each time D-pad Down is pressed\n"
    "StartButton = R3\n";

void loadIni() {
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%lsDroneLock.ini", g_dir);
    // Settings of the test builds, which used another file name. Any other mod's freecam.ini is left alone.
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        wchar_t before[MAX_PATH], v[16];
        swprintf(before, MAX_PATH, L"%lsfreecam.ini", g_dir);
        GetPrivateProfileStringW(L"Tuning", L"ExitBlendMs", L"", v, 16, before);
        if (v[0]) CopyFileW(before, path, TRUE);
    }
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        if (FILE* f = _wfopen(path, L"wb")) { fwrite(kDefaultIni, 1, sizeof(kDefaultIni) - 1, f); fclose(f); }
    }
    // Files from before 1.2.0 only name the numpad key. Lines nobody changed get the new keys too.
    const bool upgrade=GetPrivateProfileIntW(L"Keys",L"Layout",1,path)<2;
    if(upgrade) {
        wchar_t kept[MAX_PATH];swprintf(kept,MAX_PATH,L"%lsDroneLock.ini.before-1.2.0",g_dir);
        CopyFileW(path,kept,TRUE);
        WritePrivateProfileStringW(L"Keys",L"Layout",L"2",path);
        logf("DroneLock.ini: added the WASD and mouse keys, your own changes are kept");
    }
    char used[900];int at=0;
    for(auto& a:kActions) {
        wchar_t w[160];char text[160],bad[64]="";Bind standard;
        parseBind(a.standard,standard,bad,sizeof bad);
        GetPrivateProfileStringW(L"Keys",a.name,L"",w,160,path);
        WideCharToMultiByte(CP_ACP,0,w,-1,text,160,nullptr,nullptr);
        Bind got,old;const bool given=w[0]!=0;
        bool good=given&&parseBind(text,got,bad,sizeof bad);
        if(upgrade&&(!given||(good&&parseBind(a.before,old,bad,sizeof bad)&&!memcmp(&got,&old,sizeof got)))) {
            wchar_t value[64];MultiByteToWideChar(CP_ACP,0,a.standard,-1,value,64);
            WritePrivateProfileStringW(L"Keys",a.name,value,path);
            got=standard;good=true;snprintf(text,sizeof text,"%s",a.standard);
        }
        if(given&&!good) logf("DroneLock.ini: %ls = %s: '%s' is not a key name, using %s",a.name,text,bad,a.standard);
        g_keys.*a.bind=good?got:standard;
        if(at<(int)sizeof used-90) at+=snprintf(used+at,sizeof used-at,"%s%ls=%s",at?" | ":"",a.name,good?text:a.standard);
    }
    logf("keys from %lsDroneLock.ini: %s",g_dir,used);
    auto num = [&](const wchar_t* name, float& out) {
        wchar_t w[64];
        GetPrivateProfileStringW(L"Tuning", name, L"", w, 64, path);
        if (w[0]) { float v = (float)_wtof(w); if (std::isfinite(v) && v > 0) out = v; }
    };
    num(L"Speed", g_speed); num(L"FastMultiplier", g_fastMul); num(L"SlowMultiplier", g_slowMul);
    num(L"RollDegreesPerSecond", g_rollRate); num(L"ZoomRate", g_zoomRate);
    g_invertStrafe = GetPrivateProfileIntW(L"Tuning", L"InvertStrafe", 0, path) != 0;
    g_worldVertical = GetPrivateProfileIntW(L"Tuning", L"WorldVertical", 1, path) != 0;
    g_mouseLook = GetPrivateProfileIntW(L"Tuning", L"MouseLook", 1, path) != 0;
    g_invertMouseY = GetPrivateProfileIntW(L"Tuning", L"InvertMouseY", 0, path) != 0;
    num(L"MouseSensitivity", g_mouseSens);
    g_pauseTime = GetPrivateProfileIntW(L"Tuning", L"PauseTime", 1, path) != 0;
    g_drone = GetPrivateProfileIntW(L"Tuning", L"DroneFlight", 1, path) != 0;
    num(L"Acceleration", g_accel); num(L"Damping", g_damping);
    { wchar_t w[64]; GetPrivateProfileStringW(L"Tuning", L"LookSmoothing", L"", w, 64, path);
      if (w[0]) { float v=(float)_wtof(w); if (std::isfinite(v)) g_lookSmooth=fmaxf(0.f,fminf(.9f,v)); }
      GetPrivateProfileStringW(L"Tuning", L"ExitBlendMs", L"", w, 64, path);
      if (w[0]) { float v=(float)_wtof(w); if (std::isfinite(v)) g_exitBlendMs=fmaxf(0.f,fminf(3000.f,v)); } }
    {
        wchar_t w[64];
        GetPrivateProfileStringW(L"Tuning", L"PauseTimeScale", L"", w, 64, path);
        if (w[0]) { float v = (float)_wtof(w); if (std::isfinite(v) && v >= 0.0f && v <= 1.0f) g_pauseScale = v; }
    }
}

// VISE can run a plugin from a copy in plugins\\.vise-hot. The settings the player edits are one folder up.
void leaveCopyFolder(wchar_t* dir) {
    size_t n=wcslen(dir);const wchar_t* copy=L"\\.vise-hot\\";const size_t k=wcslen(copy);
    if(n>k&&!_wcsicmp(dir+n-k,copy)) dir[n-k+1]=0;
}
// Set by the watcher thread when DroneLock.ini was saved; the camera thread then reads it again.
std::atomic<bool> iniChanged{false};
DWORD WINAPI watchIni(void*) {
    wchar_t path[MAX_PATH];swprintf(path,MAX_PATH,L"%lsDroneLock.ini",g_dir);
    auto stamp=[&]{WIN32_FILE_ATTRIBUTE_DATA d{};
        return GetFileAttributesExW(path,GetFileExInfoStandard,&d)?ULONGLONG(d.ftLastWriteTime.dwHighDateTime)<<32|d.ftLastWriteTime.dwLowDateTime:0ull;};
    for(ULONGLONG seen=stamp();;) {
        Sleep(500);
        auto now=stamp();
        if(now&&now!=seen) {seen=now;Sleep(150);iniChanged.store(true);}
    }
}

// ---- input ----------------------------------------------------------------
// Wheel notches since the last camera frame, and the ones this frame may use.
std::atomic<long> g_wheel{0};
int wheelNow=0;
bool gameFocused() {
    HWND w = GetForegroundWindow();
    if (!w) return false;
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}
bool down(int vk) { return vk>0 && vk<0x100 && (GetAsyncKeyState(vk) & 0x8000) != 0; }
bool down(const Bind& b) { for(int v:b.vk) if(down(v)) return true; return false; }
int notches(const Bind& b) { return wheelNow>0&&b.has(kWheelUp)?wheelNow:wheelNow<0&&b.has(kWheelDown)?-wheelNow:0; }
// In the shower scene the letter keys stay the game's: only numpad keys turn the camera,
// unless the action has none.
bool downInShower(const Bind& b) {
    bool pad=false;
    for(int v:b.vk) if(v>=VK_NUMPAD0&&v<=VK_DIVIDE) {pad=true;if(down(v)) return true;}
    return !pad&&down(b);
}
// Losing focus must not end a shot. Keyboard and mouse need focus, as those keys belong to the
// program in front; the controller counts as long as the game window is not minimised.
bool padAllowed(bool focus, bool knownWindow, bool minimised) { return focus || (knownWindow && !minimised); }
bool controllerActive(bool focus) {
    static std::atomic<HWND> game{nullptr};
    if (focus) { game.store(GetForegroundWindow()); return true; }
    HWND w = game.load();
    return padAllowed(false, w && IsWindow(w), w && IsIconic(w));
}

// Sample the key edge before checking modifiers. Adding Ctrl to a held F3 must not toggle.
bool freecamShortcut(bool edge, bool /*ctrl*/, bool alt, bool shift) {
    return edge && !alt && !shift;
}

struct Edge { bool was = false; bool pressed(int vk, bool focus) {
    bool now = focus && down(vk); bool p = now && !was; was = now; return p; }
    bool pressed(const Bind& b, bool focus) {
    bool now = focus && down(b); bool p = (now && !was) || (focus && notches(b)); was = now; return p; } };

// ---- mouse ----------------------------------------------------------------
// VODKA owns the process's raw mouse registration (and takes it back if
// anything else registers). So the freecam doesn't register anything: it
// wraps three of vodka.exe's own imports and copies what VODKA sees.
//   1. GetRawInputData: every raw relative mouse report (counts, 1000 Hz+).
//   2. GetCursorPos + SetCursorPos: when VODKA reads the cursor and puts it
//      back at the centre, the distance is a mouse move (its cursor path).
//   3. Neither active: the freecam reads and recentres the cursor itself.
// Every call still goes to Windows unchanged; nothing is blocked.
HINSTANCE g_self = nullptr;
std::atomic<long> g_rawX{0}, g_rawY{0};    // source 1
std::atomic<long> g_passX{0}, g_passY{0}; // all raw mouse movement, for the exit log only
std::atomic<long> g_curX{0}, g_curY{0};    // source 2
std::atomic<long long> g_rawSeen{0}, g_curSeen{0};  // GetTickCount64 of last use
std::atomic<bool> g_mouseWanted{false};
std::atomic<bool> g_mouseHooked{false};
int g_diagSrc = 0;  // which mouse sources moved the freecam (camera thread)

using GetRawInputData_t = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
using GetCursorPos_t = BOOL(WINAPI*)(LPPOINT);
using SetCursorPos_t = BOOL(WINAPI*)(int, int);
GetRawInputData_t g_origRaw = nullptr;
GetCursorPos_t g_origGetCur = nullptr;
SetCursorPos_t g_origSetCur = nullptr;
std::atomic<bool> restoringView{false};
std::atomic<ULONGLONG> exitLookAt{0};
thread_local POINT t_lastGet{};
thread_local unsigned long long t_lastGetAt = 0;

void noteWheel(const RAWMOUSE& m) {
    if((m.usButtonFlags&RI_MOUSE_WHEEL)&&g_mouseWanted.load(std::memory_order_relaxed)) g_wheel.fetch_add(SHORT(m.usButtonData)>0?1:-1);
}
using GetRawInputBuffer_t = UINT(WINAPI*)(PRAWINPUT, PUINT, UINT);
GetRawInputBuffer_t g_origBuffer = nullptr;
UINT WINAPI bufferWrap(PRAWINPUT data, PUINT size, UINT hdr) {
    UINT n=g_origBuffer(data,size,hdr);
    if(!data||n==(UINT)-1) return n;
    auto* p=reinterpret_cast<const uint8_t*>(data);
    for(UINT i=0;i<n;i++) {
        auto* ri=reinterpret_cast<const RAWINPUT*>(p);
        if(ri->header.dwSize<sizeof(RAWINPUTHEADER)) break;
        if(ri->header.dwType==RIM_TYPEMOUSE) {
            auto& m=ri->data.mouse;noteWheel(m);
            if(!(m.usFlags&MOUSE_MOVE_ABSOLUTE)&&(m.lLastX||m.lLastY)) {
                if(restoringView.load()&&labs(m.lLastX)+labs(m.lLastY)>=2) exitLookAt=GetTickCount64();
                if(g_mouseWanted.load()) {g_rawX+=m.lLastX;g_rawY+=m.lLastY;g_rawSeen=(long long)GetTickCount64();}
            }
        }
        p+=(ri->header.dwSize+7)&~7u;
    }
    return n;
}

UINT WINAPI rawWrap(HRAWINPUT h, UINT cmd, LPVOID data, PUINT size, UINT hdr) {
    UINT r = g_origRaw(h, cmd, data, size, hdr);
    if (cmd == RID_INPUT && data && r != (UINT)-1 && r >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE)) {
        auto* pi = static_cast<const RAWINPUT*>(data);
        if (pi->header.dwType == RIM_TYPEMOUSE) noteWheel(pi->data.mouse);
        if (pi->header.dwType == RIM_TYPEMOUSE && !(pi->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            g_passX.fetch_add(labs(pi->data.mouse.lLastX)); g_passY.fetch_add(pi->data.mouse.lLastY);
        }
    }
    if (cmd == RID_INPUT && data && r != (UINT)-1 && r >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE)
        && (g_mouseWanted.load(std::memory_order_relaxed) || restoringView.load())) {
        auto* ri = static_cast<const RAWINPUT*>(data);
        if (ri->header.dwType == RIM_TYPEMOUSE && !(ri->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            long x = ri->data.mouse.lLastX, y = ri->data.mouse.lLastY;
            if (x || y) {
                if(restoringView.load() && labs(x)+labs(y)>=2) exitLookAt=GetTickCount64();
                if(!g_mouseWanted.load()) return r;
                g_rawX.fetch_add(x, std::memory_order_relaxed);
                g_rawY.fetch_add(y, std::memory_order_relaxed);
                g_rawSeen.store((long long)GetTickCount64(), std::memory_order_relaxed);
            }
        }
    }
    return r;
}

BOOL WINAPI getCurWrap(LPPOINT p) {
    BOOL ok = g_origGetCur(p);
    if (ok && p) { t_lastGet = *p; t_lastGetAt = GetTickCount64(); }
    return ok;
}

BOOL WINAPI setCurWrap(int x, int y) {
    // VODKA's recentre: it just read the cursor on this thread, then puts it
    // at the centre. What it moved back is what the mouse moved.
    if (g_mouseWanted.load(std::memory_order_relaxed) && t_lastGetAt
        && GetTickCount64() - t_lastGetAt < 50) {
        long dx = t_lastGet.x - x, dy = t_lastGet.y - y;
        if ((dx || dy) && labs(dx) < 4000 && labs(dy) < 4000) {
            g_curX.fetch_add(dx, std::memory_order_relaxed);
            g_curY.fetch_add(dy, std::memory_order_relaxed);
            g_curSeen.store((long long)GetTickCount64(), std::memory_order_relaxed);
        }
    }
    t_lastGetAt = 0;
    return g_origSetCur(x, y);
}

// Replaces one import of `module` (from user32.dll) with `wrap`; returns the
// original function, or null if the module doesn't import it.
void* patchImport(HMODULE module, const char* name, void* wrap, const char* library="user32.dll") {
    auto* base = reinterpret_cast<uint8_t*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<char*>(base + d->Name), library) != 0) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (strcmp(reinterpret_cast<char*>(ibn->Name), name) != 0) continue;
            void* orig = reinterpret_cast<void*>(slots->u1.Function);
            DWORD old;
            if (!VirtualProtect(&slots->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) return nullptr;
            slots->u1.Function = reinterpret_cast<ULONGLONG>(wrap);
            VirtualProtect(&slots->u1.Function, sizeof(void*), old, &old);
            return orig;
        }
    }
    return nullptr;
}

// The program that reads the mouse and the pad: the runner's exe, or the library that holds the
// runner's code in the native versions of Tequila and VODKA.
void* patchRunner(const char* name, void* wrap, const char* library="user32.dll") {
    void* original=nullptr;
    for(const wchar_t* part:{(const wchar_t*)nullptr,L"tequila_native.dll",L"hustler_game.dll"}) {
        HMODULE m=GetModuleHandleW(part);
        void* o=m?patchImport(m,name,wrap,library):nullptr;
        if(o&&o!=wrap&&!original) original=o;
    }
    return original;
}

template <class F> F fromUser32(const char* name) {
    FARPROC f = GetProcAddress(GetModuleHandleW(L"user32.dll"), name);
    F out; memcpy(&out, &f, sizeof(out)); return out;
}

// Only the game's XInput consumer sees neutral axes. Camera input continues
// to use our own XInput import. Expire the request if camera updates stop.
std::atomic<ULONGLONG> padUntil{0};
std::atomic<ULONGLONG> framingUntil{0};    // Follow Drone is unlocked: the sticks are the camera's
std::atomic<bool> manualPad{false};
std::atomic<ULONGLONG> exitChordUntil{0};   // Follow Drone is flying: Down + B is its follow switch
using ReadPad=DWORD (WINAPI*)(DWORD,XINPUT_STATE*);
ReadPad gamePadReader=nullptr;
// Hides B from the game from Down + B until B is let go.
void hideExitChord(XINPUT_GAMEPAD& pad,bool flying,bool& held){
    if(!(pad.wButtons&XINPUT_GAMEPAD_B))held=false;
    else if(flying&&(pad.wButtons&XINPUT_GAMEPAD_DPAD_DOWN))held=true;
    if(held)pad.wButtons&=~XINPUT_GAMEPAD_B;
}
void cameraControls(XINPUT_GAMEPAD& pad,bool capture,bool freecam=false){
    if(!capture)return;
    pad.sThumbLX=pad.sThumbLY=pad.sThumbRX=pad.sThumbRY=0;
    pad.bLeftTrigger=pad.bRightTrigger=0;
    pad.wButtons &= ~(XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_RIGHT_SHOULDER);
    if(freecam)pad.wButtons &= ~(XINPUT_GAMEPAD_LEFT_THUMB|XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_RIGHT|XINPUT_GAMEPAD_DPAD_UP);
}
DWORD WINAPI readGamePad(DWORD slot,XINPUT_STATE* state){
    auto status=gamePadReader(slot,state);
    if(status==ERROR_SUCCESS && state && slot<4){
        static std::atomic<DWORD> generation[4]{};
        static std::atomic<bool> prior[4]{};
        const auto tick=GetTickCount64();
        const bool capture=tick<padUntil.load()||tick<framingUntil.load();
        if(prior[slot].exchange(capture)!=capture)++generation[slot];
        state->dwPacketNumber+=generation[slot].load();
        cameraControls(state->Gamepad,capture,tick<padUntil.load());
        static thread_local bool held[4]{};
        hideExitChord(state->Gamepad,GetTickCount64()<exitChordUntil.load(),held[slot]);
    }
    return status;
}
void installGamePad(){
    auto lib=GetModuleHandleW(L"xinput1_4.dll");
    auto fn=lib?GetProcAddress(lib,"XInputGetState"):nullptr;
    if(!fn)return;
    memcpy(&gamePadReader,&fn,sizeof(fn));
    void* original=patchRunner("XInputGetState",(void*)&readGamePad,"xinput1_4.dll");
    if(original)memcpy(&gamePadReader,&original,sizeof(original));
    logf("gamepad camera isolation: %s",original?"ready":"native actions only");
}
void hookMouse() {
    // Originals first, so a call that arrives mid-patch always has one.
    g_origRaw = fromUser32<GetRawInputData_t>("GetRawInputData");
    g_origGetCur = fromUser32<GetCursorPos_t>("GetCursorPos");
    g_origSetCur = fromUser32<SetCursorPos_t>("SetCursorPos");
    if (!g_origRaw || !g_origGetCur || !g_origSetCur) { logf("mouse: user32 functions missing"); return; }
    g_origBuffer = fromUser32<GetRawInputBuffer_t>("GetRawInputBuffer");
    // If another mod wrapped these first, keep calling its wrapper.
    void* r = patchRunner("GetRawInputData", (void*)&rawWrap);
    if (r) memcpy(&g_origRaw, &r, sizeof(r));
    void* g = patchRunner("GetCursorPos", (void*)&getCurWrap);
    if (g) memcpy(&g_origGetCur, &g, sizeof(g));
    void* c = patchRunner("SetCursorPos", (void*)&setCurWrap);
    if (c) memcpy(&g_origSetCur, &c, sizeof(c));
    if (g_origBuffer) { void* b = patchRunner("GetRawInputBuffer", (void*)&bufferWrap); if (b) memcpy(&g_origBuffer, &b, sizeof(b)); }
    g_mouseHooked.store(true);
    logf("mouse: raw input %s, runner cursor path %s, own cursor fallback ready",
         r ? "copied" : "not found", (g && c) ? "copied" : "not found");
}

// Source 3: only when neither of VODKA's paths has seen the mouse for a
// moment (cursor free, e.g. a menu let it go): read the cursor's distance
// from the window centre and put it back, as VODKA does.
void ownCursorDelta(long& dx, long& dy) {
    HWND w = GetForegroundWindow();
    RECT rc; POINT cur;
    if (!w || !GetClientRect(w, &rc) || !g_origGetCur(&cur)) return;
    if (rc.right - rc.left < 16 || rc.bottom - rc.top < 16) return;
    POINT mid{(rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2};
    ClientToScreen(w, &mid);
    long x = cur.x - mid.x, y = cur.y - mid.y;
    if (x || y) { dx += x; dy += y; g_origSetCur(mid.x, mid.y); }
}

// This frame's mouse movement, from the best source that is live. The
// cursor is recentred every frame while steering, so it never piles up an
// offset that would later read as a jump.
void takeMouse(long& dx, long& dy) {
    long rx = g_rawX.exchange(0), ry = g_rawY.exchange(0);
    long cx = g_curX.exchange(0), cy = g_curY.exchange(0);
    long ox = 0, oy = 0;
    ownCursorDelta(ox, oy);
    long long now = (long long)GetTickCount64();
    bool rawLive = now - g_rawSeen.load() < 250, curLive = now - g_curSeen.load() < 250;
    if (rawLive) { dx = rx; dy = ry; g_diagSrc |= 1; }        // raw counts win
    else if (curLive) { dx = cx; dy = cy; g_diagSrc |= 2; }   // VODKA's recentre
    else { dx = ox; dy = oy; if (ox || oy) g_diagSrc |= 4; }  // the cursor itself
}

void dropMouse() {
    g_rawX.store(0); g_rawY.store(0); g_curX.store(0); g_curY.store(0);
}

// ---- time pause (on VISE's script fiber) -----------------------------------
// Natives can only be called from a script fiber, so a tiny script
// holds the time scale while freecam is on and puts it back to 1 after.
std::atomic<bool> g_pauseWanted{false};
std::atomic<bool> g_showPause{false};
std::atomic<bool> g_pauseReady{false};
using vhRegister_t = void (*)(HMODULE, void (*)());
using vhWait_t = void (*)(DWORD);
using vhInit_t = void (*)(uint64_t);
using vhPush_t = void (*)(uint64_t);
using vhCall_t = uint64_t* (*)();
using vhExists_t = BOOL (*)(uint64_t);
vhWait_t vhWait; vhInit_t vhInit; vhPush_t vhPush; vhCall_t vhCall;
const uint64_t kSetTimeScale = 0xAF7AB7A9697D509Full;  // MISC::SET_TIME_SCALE(float)

void setTimeScale(float v) {
    uint64_t cell = 0; memcpy(&cell, &v, sizeof(v));
    vhInit(kSetTimeScale); vhPush(cell); vhCall();
}

// Sample the player on the script fiber only. Never call game natives on the
// camera thread. A session tag prevents a previous shower's pivot being reused.
struct OrbitAnchor { ULONGLONG session; Vec4 pos; };
SRWLOCK pivotLock=SRWLOCK_INIT;
OrbitAnchor published{};
void droneTick();
void samplePivot() {
    auto session=showerStart.load();
    const auto now=GetTickCount64();
    static ULONGLONG idleSample=0;
    if(!session && !restoringView.load() && now-idleSample<100) return;
    if(session && now-session>600000) return;
    if(!session) idleSample=now;
    vhInit(0x6471F11FF69D8A77ull);
    auto ped=vhCall();if(!ped || !ped[0]) return;
    auto a=ped[0], b=ped[1];
    vhInit(0x6C660BB25792A0F9ull);vhPush(a);vhPush(b);vhPush(0);
    auto raw=vhCall(); if(!raw) return;
    Vec4 p{};memcpy(&p,raw,12);
    if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||
        (p.x==0 && p.y==0 && p.z==0)) return;
    AcquireSRWLockExclusive(&pivotLock);
    published={session,p};
    ReleaseSRWLockExclusive(&pivotLock);
}
bool currentPivot(ULONGLONG session,Vec4& p) {
    AcquireSRWLockShared(&pivotLock);
    auto snap=published;
    ReleaseSRWLockShared(&pivotLock);
    if(!session || snap.session!=session) return false;
    p=snap.pos;return true;
}
void pauseScript() {
    bool held = false;
    for (;;) {
        droneTick();
        samplePivot();
        if (g_pauseWanted.load(std::memory_order_relaxed)) {
            setTimeScale(g_pauseScale);       // every tick, so nothing undoes it
            if (!held) { held = true; logf("time paused (scale %.2f)", g_pauseScale); }
        } else if (held) {
            setTimeScale(1.0f);
            held = false;
            logf("time resumed");
        }
        vhWait(0);
    }
}

template <class F> F vhFn(HMODULE vh, const char* name) {
    FARPROC f = GetProcAddress(vh, name);
    F out; memcpy(&out, &f, sizeof(out)); return out;
}

bool startFiber() {
    // VISE port: the script fiber samples the player (shower orbit) and holds the time scale.
    vhWait=viseshim::wait; vhInit=viseshim::nativeInit; vhPush=viseshim::nativePush; vhCall=viseshim::nativeCall;
    if (!viseshim::startScript(pauseScript)) return false;
    g_pauseReady.store(true);
    logf("script fiber ready through VISE (player tracking%s)", ", manual time toggle");
    return true;
}

// ---- freecam state (camera thread only) -----------------------------------
bool g_on = false, g_frozen = false;
ULONGLONG previousSession=0;
bool autoShower=false, followOpening=false;
void startView(const CamFrame* f,bool pause);

float g_px, g_py, g_pz;
float g_tile=0;               // tile (raw w) the manual position is measured in
float g_velX = 0, g_velY = 0, g_velZ = 0;   // drone velocity (m/s)
CamFrame g_lastFreeFrame{};
float g_yaw = 0.0f, g_pitch = 0.0f;           // radians, the freecam's own look
float g_kr = 1.0f, g_ku = 1.0f, g_kyaw = 1.0f; // the title's axis signs, taken at F3
float g_roll = 0.0f;     // radians
float g_zoom = 1.0f;     // FOV multiplier
LARGE_INTEGER g_freq, g_last;
bool g_timeStopped = false;  // this freecam session
Edge ePause;
long g_diagFrames = 0, g_diagX = 0, g_diagY = 0; unsigned long long g_diagAt = 0;
Edge eToggle, eFreeze, eSpeedUp, eSpeedDown, eReset;

inline bool finite3(const Vec4& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline float dot3(const Vec4& a, const Vec4& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Forward from yaw/pitch (world Z up); right = forward x Z, up = right x forward,
// each flipped to the title's own sign so the image is never mirrored.
void basis(float yaw, float pitch, Vec4& r, Vec4& fw, Vec4& u, float kr, float ku) {
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    fw = {cp * cy, cp * sy, sp, fw.w};
    Vec4 r0{sy, -cy, 0.0f, 0.0f};
    Vec4 u0{r0.y * fw.z - r0.z * fw.y, r0.z * fw.x - r0.x * fw.z, r0.x * fw.y - r0.y * fw.x, 0.0f};
    r = {kr * r0.x, kr * r0.y, kr * r0.z, r.w};
    u = {ku * u0.x, ku * u0.y, ku * u0.z, u.w};
}

// Starts the freecam's look where the game's camera is looking.
void lookFromFrame(const CamFrame* f) {
    float n = sqrtf(dot3(f->fwd, f->fwd));
    if (!(n > 1e-4f)) n = 1.0f;
    float z = f->fwd.z / n;
    z = z > 1.f ? 1.f : (z < -1.f ? -1.f : z);
    g_pitch = asinf(z);
    g_yaw = atan2f(f->fwd.y, f->fwd.x);
    const float lim = 89.5f * 3.14159265f / 180.0f;
    if (g_pitch > lim) g_pitch = lim;
    if (g_pitch < -lim) g_pitch = -lim;
    Vec4 r = f->right, fw = f->fwd, u = f->up;
    basis(g_yaw, g_pitch, r, fw, u, 1.0f, 1.0f);
    g_kr = dot3(r, f->right) < 0.0f ? -1.0f : 1.0f;
    g_ku = dot3(u, f->up) < 0.0f ? -1.0f : 1.0f;
    // Which way yaw turns toward the title's right.
    Vec4 turn{-sinf(g_yaw), cosf(g_yaw), 0.0f, 0.0f};
    g_kyaw = dot3(turn, f->right) < 0.0f ? -1.0f : 1.0f;
}


// ---- controller (XInput) right stick for the shower orbit --------------------------
struct PadState { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
using XInputGetState_t = DWORD (WINAPI*)(DWORD, PadState*);
XInputGetState_t padGet = nullptr; bool padTried = false;
// Right stick as -1..1 with a dead zone; false when no pad or the stick is centred.
bool padStick(float& x, float& y) {
    x = y = 0;
    if (!padTried) {
        padTried = true;
        HMODULE m = LoadLibraryW(L"xinput1_4.dll");
        if (!m) m = LoadLibraryW(L"xinput9_1_0.dll");
        if (m) { FARPROC f = GetProcAddress(m, "XInputGetState"); memcpy(&padGet, &f, sizeof padGet); }
    }
    if (!padGet) return false;
    static ULONGLONG retry[4]{};
    const auto now=GetTickCount64();
    for (DWORD i = 0; i < 4; ++i) {
        if(now<retry[i]) continue;
        PadState st{};
        if (padGet(i, &st) != 0) {retry[i]=now+1000;continue;}
        auto axis = [](SHORT v) { float f = v / 32767.f; const float dz = .24f;
            if (fabsf(f) < dz) return 0.f; f = (fabsf(f) - dz) / (1 - dz) * (f < 0 ? -1.f : 1.f); return f * fabsf(f); };
        x = axis(st.rx); y = axis(st.ry);
        if (x != 0 || y != 0) return true;
    }
    return false;
}

bool freshMouse=true;
float orbitRadius=1.55f, orbitHeight=.22f;
void recenterOrbit() {
    orbitRadius=1.55f;orbitHeight=.22f;g_pitch=-.07f;
}
// The renderer adds the camera cell offset to the local position. The
// published frame belongs to a camera near the player, including on a cut.
// Preserve its W lane and express the player in the same 32 m XY cells.
Vec4 localPivot(Vec4 pivot,Vec4 frame) {
    pivot.x-=32.f*roundf((pivot.x-frame.x)/32.f);
    pivot.y-=32.f*roundf((pivot.y-frame.y)/32.f);
    return pivot;
}
float orbitDistance(Vec4 p,Vec4 fw,float radius) {
    // Clip the arm, never the yaw, against the measured shower walls.
    if(fabsf(p.z-184.76f)>.65f || fabsf(p.x-4.55f)>1.2f || fabsf(p.y+951.4f)>2.5f) return radius;
    auto wall=[&](float x,float y,float nx,float ny,float margin) {
        float gap=(p.x-x)*nx+(p.y-y)*ny-margin;
        float closing=fw.x*nx+fw.y*ny;
        if(closing>.0001f) radius=fminf(radius,gap/closing);
    };
    wall(3.541695f,-952.f,.99255f,-.12187f,.14f);
    wall(4.003672f,-953.58734f,.12187f,.99255f,.10f);
    wall(4.548479f,-949.15411f,-.12187f,-.99255f,.10f);
    if(fw.z>.001f) radius=fminf(radius,(p.z+orbitHeight-183.85f)/fw.z);
    if(fw.z<-.001f) radius=fminf(radius,(186.09f-p.z-orbitHeight)/(-fw.z));
    return fmaxf(.15f,radius);
}
void orbitPosition(Vec4 pivot,Vec4 fw,Vec4 frame) {
    float d=orbitDistance(pivot,fw,orbitRadius);
    auto local=localPivot(pivot,frame);
    g_px=local.x-d*fw.x;
    g_py=local.y-d*fw.y;
    g_pz=local.z+orbitHeight-d*fw.z;
}
bool filterOrbitMouse(bool active,long& dx,long& dy,bool raw=false) {
    // Recentring after activation, Ctrl or Alt-Tab is not a request to orbit.
    // Ignore single large cursor warps. Raw input can still turn continuously.
    bool stale=freshMouse || !active;
    freshMouse=!active;
    if(stale || (!raw && (labs(dx)>480 || labs(dy)>480))) {dx=dy=0;return false;}
    return dx!=0 || dy!=0;
}
void startView(const CamFrame* f,bool pause) {
    freshMouse=true;recenterOrbit();
    g_px=f->pos.x;g_py=f->pos.y;g_pz=f->pos.z;memcpy(&g_tile,&f->pos.w,4);
    g_frozen=false;g_roll=0;g_zoom=1;
    lookFromFrame(f);dropMouse();g_timeStopped=pause;
    g_diagAt=GetTickCount64();g_diagFrames=g_diagX=g_diagY=0;g_diagSrc=0;
}
void applyShowerSession(const CamFrame* f,ULONGLONG session) {
    if(session==previousSession) return;
    previousSession=session;
    if(!session) {
        if(autoShower) {
            g_on=false;g_timeStopped=false;g_frozen=false;dropMouse();
            logf("shower camera: returned to game");
        }
        autoShower=followOpening=false;
    } else if(!g_on || autoShower) {
        g_on=true;autoShower=true;followOpening=true;startView(f,false);
        logf("shower orbit v12: ready, time running");
    }
}

// The game may publish the closing door shot in the original bathroom.
 // Only compensate frames located on that floor during a moved exit.
struct ClosingView { Vec4 home,delta; ULONGLONG until; };
SRWLOCK closingLock=SRWLOCK_INIT;
ClosingView closing{};
void publishExit(const float* origin,const float* delta) {
    ClosingView c{};memcpy(&c.home,origin,12);memcpy(&c.delta,delta,12);
    c.until=GetTickCount64()+5500;
    AcquireSRWLockExclusive(&closingLock);closing=c;ReleaseSRWLockExclusive(&closingLock);
}
// The game blends between two floors. A binary floor test creates a jump
// of 4.62 m halfway through that blend. Map the intermediate camera positions
// continuously into the height range of the local closing and gameplay shots.
bool localizeView(CamFrame* f,const ClosingView& c,ULONGLONG now) {
    if(now>=c.until || fabsf(c.delta.z)<3.0f) return false;
    auto home=localPivot(c.home,f->pos);
    float dx=f->pos.x-home.x,dy=f->pos.y-home.y,dz=f->pos.z-home.z;
    if(dx*dx+dy*dy>64.f) return false;
    if(c.delta.z>=-3.f) {
        if(!(fabsf(dz)<2.35f && dx*dx+dy*dy<16.f && fabsf(dz)<fabsf(dz-c.delta.z))) return false;
        f->pos.x+=c.delta.x;f->pos.y+=c.delta.y;f->pos.z+=c.delta.z;
        return true;
    }
    float localZ=home.z+c.delta.z;
    float low=localZ+1.10f; // normal camera in this room is about 186.03 m
    float high=home.z+.25f;
    if(f->pos.z<=low || dz>3.6f) return false;
    float weight=fminf(1.f,(f->pos.z-low)/(high-low));
    f->pos.x+=weight*c.delta.x;
    f->pos.y+=weight*c.delta.y;
    f->pos.z=fminf(low,f->pos.z+weight*c.delta.z);
    return true;
}
struct SavedShot {
    CamFrame frame{};
    Vec4 player{};
    ULONGLONG at=0;
};
SavedShot preview{},entry{};
struct ExitBlend {
    ULONGLONG id=0,handBack=0,matchedAt=0;
    bool done=false,settled=false,haveCenter=false;
    Vec4 center{};
    CamFrame opening{};
} blend;
float smoothWeight(float t) {
    t=fminf(1.f,fmaxf(0.f,t));return t*t*(3.f-2.f*t);
}
float angleMix(float a,float b,float t) {
    return a+remainderf(b-a,6.283185307f)*t;
}
// Interpolate the boom around the player. A straight line through the center
// could put the camera inside the player when the views are opposed.
void blendShot(CamFrame* out,const CamFrame& a,const CamFrame& b,Vec4 pivot,float t) {
    auto mix=[t](float x,float y){return x+(y-x)*t;};
    float ax=a.pos.x-pivot.x,ay=a.pos.y-pivot.y,bx=b.pos.x-pivot.x,by=b.pos.y-pivot.y;
    float radius=mix(hypotf(ax,ay),hypotf(bx,by));
    float angle=angleMix(atan2f(ay,ax),atan2f(by,bx),t);
    out->pos.x=pivot.x+radius*cosf(angle);out->pos.y=pivot.y+radius*sinf(angle);
    out->pos.z=mix(a.pos.z,b.pos.z);out->fov=mix(a.fov,b.fov);
    float yaw=angleMix(atan2f(a.fwd.y,a.fwd.x),atan2f(b.fwd.y,b.fwd.x),t);
    float pitch=mix(asinf(fmaxf(-1.f,fminf(1.f,a.fwd.z))),asinf(fmaxf(-1.f,fminf(1.f,b.fwd.z))));
    Vec4 r=out->right,fw=out->fwd,u=out->up;
    float signR=b.fwd.y*b.right.x-b.fwd.x*b.right.y<0?-1.f:1.f;
    float signU=b.up.z<0?-1.f:1.f;
    basis(yaw,pitch,r,fw,u,signR,signU);
    out->right=r;out->fwd=fw;out->up=u;
    if(t>=1.f) {
        memcpy(&out->right,&b.right,12);memcpy(&out->up,&b.up,12);memcpy(&out->fwd,&b.fwd,12);
        memcpy(&out->pos,&b.pos,12);
    }
}
bool readPlayer(Vec4& player) {
    AcquireSRWLockShared(&pivotLock);auto sample=published;ReleaseSRWLockShared(&pivotLock);
    player=sample.pos;
    return finite3(player) && dot3(player,player)>0;
}
CamFrame relativeShot(CamFrame view,Vec4 oldPlayer,Vec4 newPlayer) {
    auto p=localPivot(oldPlayer,view.pos);
    view.pos.x+=newPlayer.x-p.x;view.pos.y+=newPlayer.y-p.y;view.pos.z+=newPlayer.z-p.z;
    return view;
}
void endRestore() {blend.done=true;restoringView=false;}
void followClosingCamera(CamFrame* f,const ClosingView& c,ULONGLONG now,bool focus) {
    if(!c.until) return;
    if(blend.id!=c.until) {
        blend={};blend.id=c.until;exitLookAt=0;restoringView=true;
    }
    if(blend.done) return;
    auto start=c.until-5500;
    if(now<start) return;
    auto age=now-start;
    CamFrame native=*f;
    localizeView(f,c,now);
    Vec4 player{};
    if(!readPlayer(player) || !entry.at || !std::isfinite(entry.frame.fov)) {
        static ULONGLONG said=0; if(said!=c.until){said=c.until;logf("exit camera: no saved shot (player %d, sample %d)",readPlayer(player),entry.at!=0);}
        if(now>=c.until) endRestore();
        return;
    }
    Vec4 home={c.home.x+c.delta.x,c.home.y+c.delta.y,c.home.z+c.delta.z,0};
    auto beyondRange=[](Vec4 a,Vec4 b,float lim) {
        float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;return x*x+y*y+z*z>lim*lim;
    };
    if(beyondRange(entry.player,home,2.75f) || beyondRange(player,home,3.0f)) {
        if(!blend.haveCenter && now<c.until) return;
        endRestore();return;
    }
    auto pivot=localPivot(player,native.pos);
    CamFrame target=relativeShot(entry.frame,entry.player,pivot);
    if(beyondRange(target.pos,pivot,5.f) || beyondRange(native.pos,pivot,9.f)) {endRestore();return;}
    // Keep the door handoff local, then return to the pre-Y view. The blend
    // starts from one stable frame instead of chasing the engine's rising view.
    if(age<950) return;
    if(!blend.haveCenter) {
        blend.opening=*f;blend.center=player;blend.haveCenter=true;
        logf("exit camera: restoring saved height %.3f, native %.3f",target.pos.z,native.pos.z);
    }
    if(age>=1850 && !blend.settled) {
        blend.settled=true;blend.center=player;
        logf("exit camera: settled at %.3f, native %.3f",target.pos.z,native.pos.z);
    }
    if(blend.haveCenter && !blend.handBack) {   // any input after 0.95 s hands the camera back
        float sx=0,sy=0;
        bool input=focus && (exitLookAt.load()>start+950 || padStick(sx,sy) ||
                   down('W')||down('S')||down('A')||down('D')||down(VK_RBUTTON)||down(VK_ESCAPE));
        bool matches=!beyondRange(native.pos,target.pos,.09f) && dot3(native.fwd,target.fwd)>.998f;
        if(!matches) blend.matchedAt=0;
        else if(!blend.matchedAt) blend.matchedAt=now;
        const bool stable=blend.matchedAt && now-blend.matchedAt>=500 && now>=c.until;
        if(input || beyondRange(player,blend.center,.14f) || stable || (blend.settled && now-start>=3000) || fabsf(native.fov-target.fov)>22.f) {
            blend.handBack=now;
            logf("exit camera: returning to gameplay, matched %d, input %d",matches,input);
        }
    }
    if(blend.handBack) {
        float w=smoothWeight(float(now-blend.handBack)/400.f);
        auto dest=*f;
        blendShot(f,target,dest,pivot,w);
        if(w>=1.f) endRestore();
    } else if(blend.settled) {
        blendShot(f,target,target,pivot,1.f);
    } else {
        auto from=relativeShot(blend.opening,blend.center,pivot);
        blendShot(f,from,target,pivot,smoothWeight(float(age-950)/900.f));
    }
}
// The map and pause menu stop the game's scripts, ours included. Stick values are read there, so
// they would stay frozen at their last reading.
std::atomic<ULONGLONG> lastTick{0};
bool scriptStalled(ULONGLONG now){auto t=lastTick.load();return t&&now>t&&now-t>400;}
#include "FollowDrone.h"
Bumpers freecamBumpers;
void update(CamFrame* f) {
    if (!finite3(f->pos) || !finite3(f->fwd)) return;

    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    float dt = g_last.QuadPart ? float(now.QuadPart - g_last.QuadPart) / float(g_freq.QuadPart) : 0.0f;
    g_last = now;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;

    const bool focus = gameFocused();
    if(iniChanged.exchange(false)) {logf("DroneLock.ini was saved, reading it again");loadIni();}
    wheelNow=int(g_wheel.exchange(0));
    ULONGLONG session=showerStart.load();
    if(session && GetTickCount64()-session>600000) session=0;
    auto stamp=GetTickCount64();
    // Read physical key transitions on the camera thread even in scripted scenes.
    // Consume edges during Follow Drone so a held exit key cannot start a second camera.
    const bool toggleEdge=eToggle.pressed(g_keys.toggle,focus);
    const bool pauseEdge=ePause.pressed(g_keys.pause,focus);
    if(droneFrame(f,dt,stamp,session!=0,focus))return;
    if(session && previousSession!=session) {
        // the shower camera now comes on before Y (when the prompt shows). The Y press is a
        // second session while the camera is already on, so keep the shot saved at the first one;
        // clearing it left the exit with no shot to return to, and the native view rose to the roof.
        if(g_on && autoShower && entry.at) {
            logf("shower camera: Y pressed, keeping pre-prompt sample, height %.3f",entry.frame.pos.z);
        } else {
            entry=preview;
            if(!entry.at || stamp-entry.at>400 || g_on) entry={};
            logf("shower camera: pre-Y sample %d, height %.3f",entry.at!=0,entry.frame.pos.z);
        }
    }
    if(session || g_on) endRestore();
    applyShowerSession(f,session);
    if(!session && !g_on) {
        AcquireSRWLockShared(&closingLock);auto c=closing;ReleaseSRWLockShared(&closingLock);
        float nativeZ=f->pos.z;
        followClosingCamera(f,c,stamp,focus);
        { static ULONGLONG nextTrace=0;
          if(c.until && stamp<c.until+16000 && stamp>=nextTrace) { nextTrace=stamp+500; Vec4 pl{}; readPlayer(pl);
              long mx=g_passX.exchange(0), my=g_passY.exchange(0);
              logf("exit trace +%llu ms: native z %.3f, shown z %.3f, player z %.3f, mouse x %ld y %+ld, keys %d%d%d%d",stamp-(c.until-5500),nativeZ,f->pos.z,pl.z,mx,my,
                   (int)down('W'),(int)down('A'),(int)down('S'),(int)down('D')); } }
        Vec4 player{};
        if(readPlayer(player)) preview={*f,player,stamp};
    }
    static ULONGLONG blendOutAt=0; CamFrame& lastFree=g_lastFreeFrame;
    if(freecamShortcut(toggleEdge,down(VK_CONTROL),down(VK_MENU)&&!g_on,down(VK_SHIFT)&&!g_on)) {
        if(g_on && !autoShower && g_exitBlendMs>0) blendOutAt=GetTickCount64();
        g_on=!g_on; autoShower=g_on && session; followOpening=false;
        g_velX=g_velY=g_velZ=0;
        if(g_on) {
            startView(f,!session && g_pauseTime);
            freecamBumpers.begin();showBumpers(freecamBumpers);
            if(autoShower) recenterOrbit();
            else {   // keep the tilt the game's shot had; X or D-pad Up levels it
                Vec4 r{},fw{},u{};basis(g_yaw,g_pitch,r,fw,u,g_kr,g_ku);
                g_roll=atan2f(dot3(f->right,u),dot3(f->right,r));
                if(!std::isfinite(g_roll)||fabsf(g_roll)<.002f) g_roll=0;
            }
        }
        logf("freecam %s",g_on?"on":"off");
    }
    // Keep the opening framing until the first deliberate input. Holding Ctrl
    // during the hand minigame leaves the mouse exclusively to the game.
    bool handMode=autoShower && focus && down(VK_CONTROL);
    const bool ownLook = g_mouseLook && g_mouseHooked.load(std::memory_order_relaxed);
    g_mouseWanted.store(g_on && ownLook && !g_frozen && focus && !handMode, std::memory_order_relaxed);
    if (g_on && pauseEdge) {
        g_timeStopped = !g_timeStopped;
        logf("time %s (F2)", g_timeStopped ? "stopped" : "running");
    }
    g_pauseWanted.store(g_on && g_timeStopped, std::memory_order_relaxed);
    g_showPause.store(g_on, std::memory_order_release);
    manualPad.store(g_on && !autoShower && controllerActive(focus) && !scriptStalled(stamp));
    padUntil.store(manualPad.load()?stamp+400:0);
    if (!g_on) {
        // glide from the last freecam view back to the game camera instead of cutting.
        if(blendOutAt) {
            float t=float(GetTickCount64()-blendOutAt)/g_exitBlendMs;
            if(t>=1.f) blendOutAt=0;
            else {
                float w=1.f-smoothWeight(t);
                auto mix=[w](float a,float b){return b+(a-b)*w;};
                Vec4 lp=lastFree.pos;
                short from[2],to[2];memcpy(from,&lp.w,4);memcpy(to,&f->pos.w,4);
                lp.x+=32.f*(from[0]-to[0]);lp.y+=32.f*(from[1]-to[1]);
                float yaw=angleMix(atan2f(f->fwd.y,f->fwd.x),atan2f(lastFree.fwd.y,lastFree.fwd.x),w);
                float pitch=mix(asinf(fmaxf(-1.f,fminf(1.f,lastFree.fwd.z))),asinf(fmaxf(-1.f,fminf(1.f,f->fwd.z))));
                Vec4 r=f->right,fw=f->fwd,u=f->up;
                float signR=f->fwd.y*f->right.x-f->fwd.x*f->right.y<0?-1.f:1.f, signU=f->up.z<0?-1.f:1.f;
                basis(yaw,pitch,r,fw,u,signR,signU);
                f->right=r;f->fwd=fw;f->up=u;
                f->pos.x=mix(lp.x,f->pos.x);f->pos.y=mix(lp.y,f->pos.y);f->pos.z=mix(lp.z,f->pos.z);
                if(std::isfinite(lastFree.fov)&&std::isfinite(f->fov)) f->fov=mix(lastFree.fov,f->fov);
            }
        }
        return;
    }
    blendOutAt=0;

    if(handMode) dropMouse();
    if (eFreeze.pressed(g_keys.freeze, focus)) {
        g_frozen = !g_frozen;
        if (!ownLook && g_frozen) lookFromFrame(f);
    }

    Vec4 r = f->right, fw = f->fwd, u = f->up;
    Vec4 pivot{};
    if(autoShower && !currentPivot(session,pivot)) return;
    const auto sticks=manualPad.load()?manualAxes():XINPUT_GAMEPAD{};
    if(manualPad.load()) {
        freecamBumpers.step(sticks.wButtons,stamp);showBumpers(freecamBumpers);
        g_roll=remainderf(g_roll+freecamBumpers.bank(sticks.wButtons)*g_rollRate*.017453293f*dt,6.2831853f);
        if(Bumpers::level(sticks.wButtons)) g_roll=0;
    }
    // Keys that also belong to the game wait while a menu or the map is open.
    const bool typing=focus&&!scriptStalled(stamp);
    if (ownLook || g_frozen || autoShower || manualPad.load()) {
        long dx = 0, dy = 0;
        if (ownLook && !g_frozen && focus && !handMode) takeMouse(dx, dy);
        if(autoShower) filterOrbitMouse(ownLook && focus && !handMode && !g_frozen,dx,dy,GetTickCount64()-g_rawSeen.load()<250);
        if(followOpening) {
            g_px=f->pos.x;g_py=f->pos.y;g_pz=f->pos.z;lookFromFrame(f);
            bool move=false;
            for(auto b:{&Keys::fwd,&Keys::back,&Keys::left,&Keys::right,&Keys::up,&Keys::down,
                        &Keys::rollLeft,&Keys::rollRight,&Keys::zoomIn,&Keys::zoomOut}) move|=focus&&downInShower(g_keys.*b);
            float sx0,sy0; bool stick=focus && padStick(sx0,sy0);
            if(!move && !stick && !g_frozen && labs(dx)+labs(dy)<2) return;
            followOpening=false;recenterOrbit();
            auto local=localPivot(pivot,f->pos);
            logf("shower orbit: following player %.3f %.3f %.3f, local %.3f %.3f, camera %.3f %.3f %.3f",pivot.x,pivot.y,pivot.z,local.x,local.y,f->pos.x,f->pos.y,f->pos.z);
        }
        if (ownLook && !g_frozen && focus && !handMode) {
            const float s = g_mouseSens * 3.14159265f / 180.0f;
            static float sdx = 0, sdy = 0;   // optional look smoothing
            float k = g_lookSmooth > 0 ? powf(g_lookSmooth, dt * 60.f) : 0.f;
            sdx = sdx * k + float(dx) * (1.f - k); sdy = sdy * k + float(dy) * (1.f - k);
            g_yaw += g_kyaw * sdx * s;
            g_pitch += (g_invertMouseY ? 1.0f : -1.0f) * sdy * s;
            const float lim = (autoShower?78.f:89.5f) * 3.14159265f / 180.0f;
            if (g_pitch > lim) g_pitch = lim;
            if (g_pitch < -lim) g_pitch = -lim;
            g_yaw = remainderf(g_yaw, 2.0f * 3.14159265f);  // spins forever, stays precise
        }
        if(manualPad.load() && !g_frozen){
            g_yaw=remainderf(g_yaw+g_kyaw*bumperYaw(freecamBumpers.turning(sticks.wButtons),axis(sticks.sThumbRX))*2.6f*dt,6.2831853f);
            g_pitch=fmaxf(-1.562f,fminf(1.562f,g_pitch+axis(sticks.sThumbRY)*(g_invertMouseY?-1.f:1.f)*1.6f*dt));
        }
        if(autoShower && focus && !g_frozen) {
            float sx,sy;
            if(padStick(sx,sy)) {
                g_yaw += g_kyaw * sx * 2.6f * dt;                       // full turns, no limit
                g_pitch += (g_invertMouseY ? -1.f : 1.f) * sy * 1.6f * dt;
                const float lim = 78.f * 3.14159265f / 180.0f;
                if (g_pitch > lim) g_pitch = lim;
                if (g_pitch < -lim) g_pitch = -lim;
                g_yaw = remainderf(g_yaw, 2.0f * 3.14159265f);
            }
        }
        if(autoShower && focus && !down(VK_CONTROL)) {   // Ctrl+numpad belongs to the shower fit keys
            float rate=(downInShower(g_keys.slow)?.25f:downInShower(g_keys.fast)?2.f:1.f)*dt;
            g_yaw+=g_kyaw*rate*1.65f*(int(downInShower(g_keys.right))-int(downInShower(g_keys.left)));
            orbitRadius=fmaxf(.40f,fminf(4.f,orbitRadius+rate*(int(downInShower(g_keys.back))-int(downInShower(g_keys.fwd)))));
            orbitHeight=fmaxf(-.6f,fminf(.91f,orbitHeight+.65f*rate*(int(downInShower(g_keys.up))-int(downInShower(g_keys.down)))));
            if(downInShower(g_keys.reset)) recenterOrbit();
        }
        basis(g_yaw, g_pitch, r, fw, u, g_kr, g_ku);
        if(autoShower) orbitPosition(pivot,fw,f->pos);
        g_diagX += labs(dx); g_diagY += labs(dy);
    }
    ++g_diagFrames;
    if (GetTickCount64() - g_diagAt >= 1000) {
        static const char* src[] = {"none", "raw", "vodka-cursor", "raw+vodka-cursor", "own-cursor",
                                    "raw+own", "vodka+own", "all"};
        logf("diag: %ld camera frames, mouse moved %ld/%ld counts via %s%s%s", g_diagFrames, g_diagX, g_diagY,
             src[g_diagSrc & 7], g_frozen ? ", rotation frozen (F4)" : "", focus ? "" : ", game window not focused");
        g_diagAt = GetTickCount64(); g_diagFrames = g_diagX = g_diagY = 0; g_diagSrc = 0;
    }
    // Controller: L3 is fast until the left stick is let go, D-pad Up resets, Left and Right zoom.
    static bool padFast=false,padReset=false;
    const bool stickOut=axis(sticks.sThumbLX)!=0||axis(sticks.sThumbLY)!=0||sticks.bLeftTrigger>40||sticks.bRightTrigger>40;
    if(sticks.wButtons&XINPUT_GAMEPAD_LEFT_THUMB) padFast=true; else if(!stickOut) padFast=false;
    const bool padUp=(sticks.wButtons&XINPUT_GAMEPAD_DPAD_UP)!=0;
    if(padUp&&!padReset) {g_roll=0;g_zoom=1;}
    padReset=padUp;
    if (eSpeedUp.pressed(g_keys.speedUp, typing))   g_speed = fminf(g_speed * 1.25f, 400.0f);
    if (eSpeedDown.pressed(g_keys.speedDown, typing)) g_speed = fmaxf(g_speed / 1.25f, 0.25f);
    if (eReset.pressed(g_keys.reset, typing)&&(!autoShower||downInShower(g_keys.reset))) { g_roll = 0.0f; g_zoom = 1.0f; }

    if (focus || manualPad.load()) {
        auto key = [typing](const Bind& b) { return typing && (autoShower?downInShower(b):down(b)); };
        float rate = g_rollRate * 3.14159265f / 180.0f;
        if (key(g_keys.rollLeft))  g_roll -= rate * dt;
        if (key(g_keys.rollRight)) g_roll += rate * dt;
        const float padZoom=float((sticks.wButtons&XINPUT_GAMEPAD_DPAD_LEFT)!=0)-float((sticks.wButtons&XINPUT_GAMEPAD_DPAD_RIGHT)!=0);
        float wider=(float(key(g_keys.zoomOut))-float(key(g_keys.zoomIn))+padZoom)*dt;
        if(typing) wider+=.15f*(notches(g_keys.zoomOut)-notches(g_keys.zoomIn));
        if(wider!=0) g_zoom*=powf(g_zoomRate,wider);
        if (g_zoom < 0.02f) g_zoom = 0.02f;
        if (g_zoom > 4.0f) g_zoom = 4.0f;

        float mf = (key(g_keys.fwd) ? 1.f : 0.f) - (key(g_keys.back) ? 1.f : 0.f);
        float ms = (key(g_keys.right) ? 1.f : 0.f) - (key(g_keys.left) ? 1.f : 0.f);
        float mu = (key(g_keys.up) ? 1.f : 0.f) - (key(g_keys.down) ? 1.f : 0.f);
        mf+=axis(sticks.sThumbLY);ms+=axis(sticks.sThumbLX);
        mu+=(int(sticks.bRightTrigger)-int(sticks.bLeftTrigger))/255.f;
        if (g_invertStrafe) ms = -ms;
        float speed = autoShower ? 0.f : g_speed * (key(g_keys.fast)||padFast ? g_fastMul : 1.f) * (key(g_keys.slow) ? g_slowMul : 1.f);
        float ux = g_worldVertical ? 0.f : u.x, uy = g_worldVertical ? 0.f : u.y, uz = g_worldVertical ? 1.f : u.z;
        float wx = fw.x * mf + r.x * ms + ux * mu, wy = fw.y * mf + r.y * ms + uy * mu, wz = fw.z * mf + r.z * ms + uz * mu;
        float wl = sqrtf(wx*wx+wy*wy+wz*wz); if (wl > 1.f) { wx/=wl; wy/=wl; wz/=wl; }
        float tx = wx*speed, ty = wy*speed, tz = wz*speed;
        if (g_drone && !autoShower) {   // ease toward the wanted velocity, coast to rest when released
            float a = fminf(1.f, (wl > .01f ? g_accel : g_damping) * dt);
            g_velX += (tx-g_velX)*a; g_velY += (ty-g_velY)*a; g_velZ += (tz-g_velZ)*a;
            if (wl <= .01f && g_velX*g_velX+g_velY*g_velY+g_velZ*g_velZ < 1e-4f) g_velX=g_velY=g_velZ=0;
        } else { g_velX=tx; g_velY=ty; g_velZ=tz; }
        g_px += g_velX * dt; g_py += g_velY * dt; g_pz += g_velZ * dt;
    }

    // Roll: turn right/up about forward.
    if (g_roll != 0.0f) {
        float c = cosf(g_roll), s = sinf(g_roll);
        Vec4 r2{r.x * c + u.x * s, r.y * c + u.y * s, r.z * c + u.z * s, r.w};
        Vec4 u2{u.x * c - r.x * s, u.y * c - r.y * s, u.z * c - r.z * s, u.w};
        r = r2; u = u2;
    }

    // Rows and position: xyz only, each w stays the title's.
    f->right.x = r.x;  f->right.y = r.y;  f->right.z = r.z;
    f->fwd.x = fw.x;   f->fwd.y = fw.y;   f->fwd.z = fw.z;
    f->up.x = u.x;     f->up.y = u.y;     f->up.z = u.z;
    f->pos.x = g_px;   f->pos.y = g_py;   f->pos.z = g_pz;
    if (!autoShower) {   // the game camera can cross into another 32 m tile while this one stays put
        short from[2], to[2]; memcpy(from, &g_tile, 4); memcpy(to, &f->pos.w, 4);
        f->pos.x += 32.f * (from[0] - to[0]); f->pos.y += 32.f * (from[1] - to[1]);
    }

    if (g_zoom != 1.0f && std::isfinite(f->fov)) {
        float v = f->fov * g_zoom;
        f->fov = v < 1.0f ? 1.0f : (v > 130.0f ? 130.0f : v);
    }
    g_lastFreeFrame = *f;
}

} // namespace

// Called from the asm stub with RCX = the camera frame. Never throws.
extern "C" __declspec(dllexport) void ShowerExitView(const float* origin,const float* delta) {
    publishExit(origin,delta);
}
extern "C" void freecam_on_publish(CamFrame* f) {
    if (f) update(f);
}

// Where the stub continues: the relocated 18 entry bytes, then a jump back.
extern "C" { void* freecam_trampoline = nullptr; }

// Entry stub: saves every volatile register the publisher could read (it is
// entered by a call, so RCX/RDX/R8/R9 and XMM0-5 are preserved for it), calls
// freecam_on_publish(rcx), restores, and goes on to the trampoline.
// On entry RSP = 8 mod 16. 7 pushes -> 0 mod 16; sub 0x80 keeps it aligned.
extern "C" void freecam_stub();

namespace {

void absJump(uint8_t* at, const void* to) {
    // jmp qword ptr [rip+0]; dq to
    at[0] = 0xFF; at[1] = 0x25; memset(at + 2, 0, 4);
    memcpy(at + 6, &to, 8);
}

// For a title that is already running (Tequila loads mods late): VISE places the hook safely.
bool installThroughVise() {
    auto* h=viseshim::host;
    for(int i=0;i<300&&!(h&&viseshim::hostReady.load());++i) {Sleep(100);h=viseshim::host;}
    if(!h||!h->register_hook) {logf("VISE offers no hooks here");return false;}
    static vise_handle_t hook{};
    vise_hook_desc_v1 d{};
    d.size=sizeof d;d.target_rva=kPublisher;d.detour=reinterpret_cast<void*>(&freecam_stub);
    d.original=&freecam_trampoline;d.expected=kEntry;d.expected_len=sizeof kEntry;
    vise_status_t st=VISE_ERR_UNAVAILABLE;
    for(int i=0;i<50&&st==VISE_ERR_UNAVAILABLE;++i) {st=h->register_hook(h->ctx,&d,&hook);if(st==VISE_ERR_UNAVAILABLE)Sleep(200);}
    if(st==VISE_OK) {logf("installed at title+%#llx through VISE",(unsigned long long)kPublisher);return true;}
    logf("VISE could not place the camera hook (status %d)",(int)st);
    return false;
}

bool install(uintptr_t base) {
    uint8_t* entry = reinterpret_cast<uint8_t*>(base + kPublisher);
    if (memcmp(entry, kEntry, sizeof(kEntry)) != 0) {
        logf("not installed: unexpected code at title+%#llx (another mod, or a different build?)",
             (unsigned long long)kPublisher);
        return false;
    }
    auto* tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) { logf("not installed: VirtualAlloc failed (%lu)", GetLastError()); return false; }
    memcpy(tramp, kEntry, sizeof(kEntry));            // position-independent
    absJump(tramp + sizeof(kEntry), entry + sizeof(kEntry));
    FlushInstructionCache(GetCurrentProcess(), tramp, 64);
    freecam_trampoline = tramp;

    DWORD old;
    if (!VirtualProtect(entry, sizeof(kEntry), PAGE_EXECUTE_READWRITE, &old)) {
        logf("not installed: VirtualProtect failed (%lu)", GetLastError()); return false;
    }
    uint8_t patch[sizeof(kEntry)];
    absJump(patch, reinterpret_cast<void*>(&freecam_stub));
    memset(patch + 14, 0xCC, sizeof(patch) - 14);      // never reached
    memcpy(entry, patch, sizeof(patch));
    VirtualProtect(entry, sizeof(kEntry), old, &old);
    FlushInstructionCache(GetCurrentProcess(), entry, sizeof(kEntry));
    logf("installed at title+%#llx (base %#llx)", (unsigned long long)kPublisher, (unsigned long long)base);
    return true;
}

// The title as VISE knows it, whatever the runner named it (Tequila and VODKA Native).
uintptr_t titleFromVise() {
    if(!viseshim::hostReady.load()||!viseshim::host||!viseshim::host->target_image) return 0;
    vise_target_image_info_v1 image{};image.size=sizeof image;
    if(viseshim::host->target_image(viseshim::host->ctx,&image)!=VISE_OK) return 0;
    return image.image_size>kPublisher+sizeof kEntry?(uintptr_t)image.base_address:0;
}
DWORD WINAPI waitForTitle(void*) {
    // VODKA loads mods before it maps the title, so wait for the mapping and
    // patch before title code runs. Give up after 10 minutes.
    wchar_t exe[MAX_PATH]{};GetModuleFileNameW(nullptr,exe,MAX_PATH);
    const wchar_t* name=wcsrchr(exe,L'\\');name=name?name+1:exe;
    logf("runner: %ls",name);
    const bool tequila=!_wcsnicmp(name,L"tequila",7);
    for (int i = 0; i < 600000; ++i) {
        uintptr_t base=(uintptr_t)GetModuleHandleW(kModule);
        const bool named=base!=0;
        if(!base) base=titleFromVise();
        if (base) {
            g_title.store(base);
            if((tequila||!named)&&installThroughVise()) return 0;
            install(base);
            return 0;
        }
        Sleep(1);
    }
    logf("not installed: the game image never appeared (unsupported game build?)");
    return 0;
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        g_self = self;
        // One freecam per process, however many loaders find the file.
        wchar_t name[64];
        swprintf(name, 64, L"Local\\VIFreecam-%lu", GetCurrentProcessId());
        HANDLE once = CreateMutexW(nullptr, FALSE, name);
        if (!once || GetLastError() == ERROR_ALREADY_EXISTS) return TRUE;
        // The camera detour and the mouse imports point into this module, so
        // it must never unload (a plugin reload would free it).
        HMODULE pinned;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&DllMain), &pinned);
        GetModuleFileNameW(self, g_dir, MAX_PATH);
        if (wchar_t* slash = wcsrchr(g_dir, L'\\')) slash[1] = 0;
        leaveCopyFolder(g_dir);
        wchar_t logPath[MAX_PATH];
        swprintf(logPath, MAX_PATH, L"%lsDroneLock.log", g_dir);
        g_log = _wfopen(logPath, L"w");
        loadIni();
        QueryPerformanceFrequency(&g_freq);
        logf("DroneLock 1.3.0 for VISE loaded, waiting for the title");
        if (HANDLE t = CreateThread(nullptr, 0, waitForTitle, nullptr, 0, nullptr)) CloseHandle(t);
        if (HANDLE t = CreateThread(nullptr, 0, watchIni, nullptr, 0, nullptr)) CloseHandle(t);
        installGamePad();
        if (g_mouseLook) hookMouse();
        if (HANDLE t = CreateThread(nullptr, 0, [](void*) -> DWORD {
                for (int i = 0; i < 6000; ++i) { if (startFiber()) return 0; Sleep(100); }
                logf("VISE natives never became available: no Follow Drone or time stop");
                return 0;
            }, nullptr, 0, nullptr)) CloseHandle(t);
    }
    return TRUE;
}

// ---- VISE plugin entry -----------------------------------------------------
VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    if (!vise_host_compatible(host)) return VISE_ERR_ABI_MISMATCH;
    if (!info) return VISE_ERR_INVALID_ARG;
    *info = {sizeof(*info), VISE_ABI_MAJOR, VISE_ABI_MINOR, viseshim::view("DroneLock"), viseshim::view("1.3.0"), viseshim::view("timmyty")};
    viseshim::host = host; viseshim::hostReady = true;
    bool hasHud=host->register_hud && host->unregister_hud && host->register_hud(host->ctx,droneHud,nullptr,&droneHudId)==VISE_OK;
    viseshim::log(hasHud?"DroneLock 1.3.0 ready with HUD":"DroneLock 1.3.0 ready without HUD");
    return VISE_OK;
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    if (host != viseshim::host) return;
    if(droneHudId.id)host->unregister_hud(host->ctx,droneHudId);
    viseshim::hostReady = false;
    if (viseshim::scriptHandle.id && host->unregister_script) host->unregister_script(host->ctx, viseshim::scriptHandle);
    viseshim::host = nullptr;
}
