// KRP Timing Board - in-game TV-style timing tower for Kart Racing Pro.
// Plugin interface: GetModDataVersion 6 / GetInterfaceVersion 9 (Piboso krp_example.c).
// Build 64-bit, rename the output to .dlo, drop into the KRP plugins folder.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <algorithm>

#define EXPORT extern "C" __declspec(dllexport)

// ---- Settings: all can be changed in krp_timingboard.ini (next to the .dlo) ----
// Font file must exist in the plugins folder. Copy a .fnt font (and its image) that
// ships with KRP or another plugin there, and set font= in the ini if the name differs.
static char  g_font[260]   = "font.fnt";
static float g_x = 24, g_y = 24;      // pixels from top-left at 1080p
static float g_scale = 1.0f;          // overall size
static int   g_maxRows = 16;
static int   g_toggleKey = VK_F9;     // show / hide
static int   g_modeKey   = VK_F10;    // gap-to-leader / interval
static bool  g_visible = true, g_interval = false;

// ---- Piboso structs (copied from krp_example.c, only the ones used) ----
typedef struct { int m_iType; char m_szName[100]; char m_szTrackName[100]; float m_fTrackLength; } SRaceEvent;
typedef struct { int m_iRaceNum; char m_szName[100]; char m_szKartName[100]; char m_szKartShortName[100];
                 char m_szCategory[100]; int m_iUnactive; int m_iNumberOfGears; int m_iMaxRPM; } SRaceAddEntry;
typedef struct { int m_iRaceNum; } SRaceRemoveEntry;
typedef struct { int m_iSession, m_iSessionSeries, m_iGroup1, m_iGroup2, m_iSessionState, m_iSessionLength,
                 m_iSessionNumLaps, m_iNumEntries; int m_aiEntries[50]; int m_aiGrid[50]; int m_iConditions;
                 float m_fAirTemperature, m_fTrackTemperature; } SRaceSession;
typedef struct { int m_iSession, m_iSessionSeries, m_iSessionState, m_iSessionLength; } SRaceSessionState;
typedef struct { int m_iSession, m_iSessionSeries, m_iRaceNum, m_iLapNum, m_iInvalid, m_iLapTime;
                 int m_aiSplit[2]; float m_fSpeed; int m_iBest; } SRaceLap;
typedef struct { int m_iSession, m_iSessionSeries, m_iSessionState, m_iSessionTime, m_iNumEntries; } SRaceClassification;
typedef struct { int m_iRaceNum, m_iState, m_iBestLap; float m_fBestSpeed; int m_iBestLapNum, m_iNumLaps,
                 m_iGap, m_iGapLaps, m_iPenalty, m_iPit; } SRaceClassEntry;
typedef struct { float m_aafPos[4][2]; int m_iSprite; unsigned long m_ulColor; } SPluginQuad_t;
typedef struct { char m_szString[100]; float m_afPos[2]; int m_iFont; float m_fSize; int m_iJustify;
                 unsigned long m_ulColor; } SPluginString_t;

// ---- State ----
struct Driver { std::string name; int lastLap = 0; int lastBest = 0; };   // lastBest: 1 personal, 2 overall
struct Row { int num, state, bestLap, laps, gap, gapLaps, pit; };
static std::map<int, Driver> g_drivers;
static std::vector<Row> g_rows;
static std::string g_track, g_sessionName = "Session";
static int g_sessionNum = 0, g_numLaps = 0, g_sessionTime = 0;
static int g_fastestMs = 0, g_fastestNum = 0;
static DWORD g_popupUntil = 0;
static SPluginQuad_t g_quads[400];
static SPluginString_t g_strs[200];
static int g_nq, g_ns;

static void ClampStr(char *dst, const char *src, size_t n) { strncpy(dst, src, n - 1); dst[n - 1] = 0; }
static std::string FmtTime(int ms) {
    if (ms <= 0) return "--";
    char b[32]; int m = ms / 60000; double s = (ms % 60000) / 1000.0;
    if (m) snprintf(b, sizeof b, "%d:%06.3f", m, s); else snprintf(b, sizeof b, "%.3f", s);
    return b;
}
static const char *SessName(int s) {
    static const char *n[] = {"Testing", "Practice", "Qualify", "Warmup", "Qualify Heat", "Second Chance", "Prefinal", "Final"};
    return (s >= 0 && s <= 7) ? n[s] : "Race";
}
static std::string Upper(std::string s) { for (auto &c : s) c = (char)toupper((unsigned char)c); return s; }

// ---- Colors (ABGR) ----
static unsigned long ABGR(int r, int g, int b, int a = 255) { return ((unsigned long)a << 24) | (b << 16) | (g << 8) | r; }
static const unsigned long C_PANEL = ABGR(16, 20, 29, 235), C_ROW1 = ABGR(23, 29, 42, 235), C_ROW2 = ABGR(29, 36, 51, 235),
    C_POS = ABGR(11, 14, 21, 245), C_SIG = ABGR(255, 212, 0), C_TXT = ABGR(242, 245, 250), C_DIM = ABGR(141, 152, 174),
    C_PURPLE = ABGR(180, 92, 255), C_GREEN = ABGR(47, 209, 107), C_CYAN = ABGR(39, 196, 255), C_RED = ABGR(255, 77, 77),
    C_BLACK = ABGR(17, 17, 17);
static unsigned long KartColor(int n) {   // stable colour per race number
    static const unsigned long p[] = {ABGR(255,106,0), ABGR(39,196,255), ABGR(230,50,90), ABGR(47,209,107), ABGR(180,92,255),
        ABGR(255,212,0), ABGR(255,255,255), ABGR(255,158,199), ABGR(0,209,178), ABGR(138,160,255), ABGR(192,255,62), ABGR(255,77,77)};
    return p[(n < 0 ? -n : n) % 12];
}

// ---- Screen geometry: layout in 1080p pixels, converted to 0..1 ----
static float g_ar = 16.0f / 9.0f;
static float NX(float px) { return px / (1080.0f * g_ar); }
static float NY(float py) { return py / 1080.0f; }
static void Rect(float x, float y, float w, float h, unsigned long col) {
    if (g_nq >= 400) return;
    SPluginQuad_t &q = g_quads[g_nq++];
    float x0 = NX(x), y0 = NY(y), x1 = NX(x + w), y1 = NY(y + h);
    q.m_aafPos[0][0] = x0; q.m_aafPos[0][1] = y0;   // top-left, counter-clockwise
    q.m_aafPos[1][0] = x0; q.m_aafPos[1][1] = y1;
    q.m_aafPos[2][0] = x1; q.m_aafPos[2][1] = y1;
    q.m_aafPos[3][0] = x1; q.m_aafPos[3][1] = y0;
    q.m_iSprite = 0; q.m_ulColor = col;
}
static void Text(const std::string &s, float x, float y, float size, int justify, unsigned long col) {
    if (g_ns >= 200) return;
    SPluginString_t &t = g_strs[g_ns++];
    ClampStr(t.m_szString, s.c_str(), sizeof t.m_szString);
    t.m_afPos[0] = NX(x); t.m_afPos[1] = NY(y);
    t.m_iFont = 1; t.m_fSize = NY(size); t.m_iJustify = justify; t.m_ulColor = col;
}

static void LoadIni() {
    char path[MAX_PATH] = {0};
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&LoadIni, &self);
    GetModuleFileNameA(self, path, MAX_PATH);
    char *dot = strrchr(path, '.'); if (dot) strcpy(dot, ".ini");
    char b[64];
    GetPrivateProfileStringA("board", "font", g_font, g_font, sizeof g_font, path);
    g_x = (float)GetPrivateProfileIntA("board", "x", (int)g_x, path);
    g_y = (float)GetPrivateProfileIntA("board", "y", (int)g_y, path);
    g_maxRows = GetPrivateProfileIntA("board", "rows", g_maxRows, path);
    g_maxRows = std::max(3, std::min(40, g_maxRows));
    GetPrivateProfileStringA("board", "scale", "1.0", b, sizeof b, path); g_scale = (float)atof(b);
    if (g_scale < 0.4f || g_scale > 3.0f) g_scale = 1.0f;
    g_toggleKey = GetPrivateProfileIntA("board", "toggle_key", g_toggleKey, path);
    g_modeKey = GetPrivateProfileIntA("board", "mode_key", g_modeKey, path);
}

static bool GameFocused(RECT *rc) {
    HWND h = GetForegroundWindow(); DWORD pid = 0;
    if (!h) return false;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return false;
    GetClientRect(h, rc);
    return true;
}
static void PollKeys(bool focused) {
    static bool t0 = false, m0 = false;
    bool t = focused && (GetAsyncKeyState(g_toggleKey) & 0x8000), m = focused && (GetAsyncKeyState(g_modeKey) & 0x8000);
    if (t && !t0) g_visible = !g_visible;
    if (m && !m0) g_interval = !g_interval;
    t0 = t; m0 = m;
}

// ================= Exports required by KRP =================
EXPORT char *GetModID() { return (char *)"krp"; }
EXPORT int GetModDataVersion() { return 6; }
EXPORT int GetInterfaceVersion() { return 9; }
EXPORT int Startup(char *) { LoadIni(); return 3; }
EXPORT void Shutdown() {}

// ================= Race data (all karts in the session) =================
EXPORT void RaceEvent(void *d, int) { auto *e = (SRaceEvent *)d; g_track = e->m_szTrackName; g_drivers.clear(); g_rows.clear(); g_fastestMs = 0; g_fastestNum = 0; }
EXPORT void RaceDeinit() { g_drivers.clear(); g_rows.clear(); }
EXPORT void RaceAddEntry(void *d, int) {
    auto *e = (SRaceAddEntry *)d;
    g_drivers[e->m_iRaceNum].name = e->m_szName;
}
EXPORT void RaceRemoveEntry(void *d, int) { g_drivers.erase(((SRaceRemoveEntry *)d)->m_iRaceNum); }
EXPORT void RaceSession(void *d, int) {
    auto *s = (SRaceSession *)d;
    g_sessionNum = s->m_iSession; g_sessionName = SessName(s->m_iSession); g_numLaps = s->m_iSessionNumLaps;
    g_fastestMs = 0; g_fastestNum = 0;
}
EXPORT void RaceSessionState(void *, int) {}
EXPORT void RaceLap(void *d, int) {
    auto *l = (SRaceLap *)d;
    Driver &dr = g_drivers[l->m_iRaceNum];
    dr.lastLap = l->m_iInvalid ? 0 : l->m_iLapTime;
    dr.lastBest = l->m_iInvalid ? 0 : l->m_iBest;
    if (!l->m_iInvalid && l->m_iBest == 2) { g_fastestMs = l->m_iLapTime; g_fastestNum = l->m_iRaceNum; g_popupUntil = GetTickCount() + 5000; }
}
EXPORT void RaceClassification(void *d, int, void *arr, int elemSize) {
    auto *c = (SRaceClassification *)d;
    g_sessionTime = c->m_iSessionTime;
    g_rows.clear();
    if (elemSize < (int)sizeof(SRaceClassEntry)) return;   // struct skew between game versions: show nothing rather than garbage
    int n = c->m_iNumEntries; if (n < 0) n = 0; if (n > 100) n = 100;
    for (int i = 0; i < n; i++) {
        auto *e = (SRaceClassEntry *)((char *)arr + (size_t)i * elemSize);
        g_rows.push_back({e->m_iRaceNum, e->m_iState, e->m_iBestLap, e->m_iNumLaps, e->m_iGap, e->m_iGapLaps, e->m_iPit});
    }
}

// ================= Drawing =================
EXPORT int DrawInit(int *numSprites, char **spriteName, int *numFonts, char **fontName) {
    static char none[2] = {0, 0};
    *numSprites = 0; *spriteName = none;
    *numFonts = 1; *fontName = g_font;     // single zero-terminated name
    return 0;
}

EXPORT void Draw(int, int *nQuads, void **quads, int *nStrings, void **strings) {
    g_nq = g_ns = 0;
    RECT rc; bool focused = GameFocused(&rc);
    if (focused && rc.bottom > 0) g_ar = (float)rc.right / (float)rc.bottom;
    PollKeys(focused);
    *quads = g_quads; *strings = g_strs;
    if (!g_visible || g_rows.empty()) { *nQuads = 0; *nStrings = 0; return; }

    const float S = g_scale, W = 400 * S, RH = 32 * S, HH = 44 * S, X = g_x, Y = g_y;
    const float fs = 21 * S;
    int rows = std::min<int>((int)g_rows.size(), g_maxRows);

    // header: signal-yellow bar + lap counter
    Rect(X, Y, W, HH, C_SIG);
    Text(Upper(g_sessionName), X + 14 * S, Y + 9 * S, 26 * S, 0, C_BLACK);
    int leaderLaps = g_rows[0].laps + 1;
    char lap[40];
    if (g_numLaps > 0) snprintf(lap, sizeof lap, "LAP %d/%d", std::min(leaderLaps, g_numLaps), g_numLaps);
    else snprintf(lap, sizeof lap, "%s", FmtTime(g_sessionTime).c_str());
    Rect(X + W - 130 * S, Y, 130 * S, HH, C_BLACK);
    Text(lap, X + W - 14 * S, Y + 9 * S, 26 * S, 2, C_SIG);
    Rect(X, Y + HH, W, 5 * S, C_GREEN);

    float y = Y + HH + 5 * S;
    for (int i = 0; i < rows; i++, y += RH) {
        const Row &r = g_rows[i];
        auto it = g_drivers.find(r.num);
        std::string name = it != g_drivers.end() ? Upper(it->second.name) : "KART " + std::to_string(r.num);
        if (name.size() > 14) name.resize(14);
        Rect(X, y, W, RH, (i & 1) ? C_ROW2 : C_ROW1);
        Rect(X, y, 34 * S, RH, C_POS);
        Text(std::to_string(i + 1), X + 17 * S, y + 5 * S, fs, 1, C_TXT);
        Rect(X + 38 * S, y + 5 * S, 5 * S, RH - 10 * S, KartColor(r.num));
        Text(std::to_string(r.num), X + 50 * S, y + 6 * S, fs * 0.8f, 0, C_DIM);
        Text(name, X + 92 * S, y + 5 * S, fs, 0, r.pit ? C_CYAN : C_TXT);

        // last-lap chip: purple = overall best, green = personal best
        int lb = it != g_drivers.end() ? it->second.lastBest : 0;
        Rect(X + W - 12 * S, y + 6 * S, 6 * S, RH - 12 * S, lb == 2 ? C_PURPLE : lb == 1 ? C_GREEN : C_ROW2);

        std::string g; unsigned long gc = C_TXT;
        if (r.state == 1) { g = "DNS"; gc = C_RED; } else if (r.state == 2) { g = "OUT"; gc = C_RED; } else if (r.state == 3) { g = "DSQ"; gc = C_RED; }
        else if (r.pit) { g = "PIT"; gc = C_CYAN; }
        else if (i == 0) { g = "LEADER"; gc = C_SIG; }
        else if (r.gapLaps > 0) g = "+" + std::to_string(r.gapLaps) + (r.gapLaps == 1 ? " LAP" : " LAPS");
        else {
            int ms = g_interval ? r.gap - g_rows[i - 1].gap : r.gap;
            char b[24]; snprintf(b, sizeof b, "+%.3f", ms / 1000.0); g = b;
        }
        Text(g, X + W - 22 * S, y + 5 * S, fs, 2, gc);
    }
    // footer: fastest lap
    Rect(X, y, W, 28 * S, C_POS);
    Text(g_interval ? "INTERVAL" : "GAP TO LEADER", X + 12 * S, y + 5 * S, 16 * S, 0, C_DIM);
    Text("FASTEST " + FmtTime(g_fastestMs), X + W - 12 * S, y + 5 * S, 16 * S, 2, C_PURPLE);

    // fastest-lap lower third
    if (GetTickCount() < g_popupUntil && g_fastestNum) {
        auto it = g_drivers.find(g_fastestNum);
        std::string n = it != g_drivers.end() ? Upper(it->second.name) : "KART " + std::to_string(g_fastestNum);
        float px = X, py = 1080 - 150 * S;
        Rect(px, py, 190 * S, 62 * S, C_PURPLE);
        Text("FASTEST LAP", px + 95 * S, py + 18 * S, 24 * S, 1, C_TXT);
        Rect(px + 190 * S, py, 280 * S, 62 * S, C_PANEL);
        Text(n, px + 206 * S, py + 4 * S, 28 * S, 0, C_TXT);
        Text(FmtTime(g_fastestMs), px + 206 * S, py + 33 * S, 22 * S, 0, C_PURPLE);
    }
    *nQuads = g_nq; *nStrings = g_ns;
}
