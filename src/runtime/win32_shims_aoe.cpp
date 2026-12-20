// win32_shims_aoe.cpp -- see win32_shims_aoe.h.
//
// Source of the list: the PE32 import table of the real EMPIRES.EXE (249
// imports, 13 DLLs) diffed against every registration in src/,
// third_party/winx86/src/ and tools/rt_boot.cpp (tools/generic_pe_boot.cpp
// excluded: a separate test program, not part of the VPK). The 72 keys below
// are exactly the ones no unit registered -- i.e. the imports that reached
// Bridge::link()'s default shim, the "UNSHIMMED ... CONTROLLED STOP".
// (Last audit: Ghidra 12.2 on the analyzed EMPIRES.EXE, 254 externals in 13
// DLLs -- the extra 5 over 249 are Ghidra's DPLAYX ordinals and the 2
// MSVFW32 entries it splits per thunk.)
//
// Every entry keeps its REAL stdcall argument count: argc is the callee's
// stack cleanup, so a wrong count drifts ESP on every call (the one failure
// mode this file exists to avoid). Return values are the honest "this
// platform has no such service" answers (no IME, no CD audio, no mixer, no
// MCI video window, no codec probe, no DirectPlay object, no DBCS code page,
// no dplayx.dll version), never a fabricated success -- except
// GetTextMetricsA, which fills a plausible 16-pixel metric instead of
// leaving the caller's struct uninitialized (a garbage tmHeight would reach
// text layout as a division).
//
// Deliberately NOT here: anything registered elsewhere (re-registering would
// overwrite a working implementation -- register_shim keeps the LAST
// registration). rt_boot.cpp calls this BEFORE the other install units for
// exactly that reason.
#include "win32_shims_aoe.h"
#include "runtime/avi_player.h"
#include "runtime/midi_player.h"
#include "runtime/bridge.h"
#include "runtime/cpu.h"
#include "runtime/rt_host.h"   // g_hwnd / gread_mb
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
using namespace d2rt;

// Durable log: on the Vita only wx86_vita_progress_c() reaches boot_progress.txt
// (stderr is invisible), same as win32_shims_misc.cpp does.
extern "C" void wx86_vita_progress_c(const char* msg);
// Text held by a system-class child window (the EDIT box of the New Player
// screen) -- see the edit model in win32_shims_user32_d2.cpp. Weak: a test
// program that links this unit alone must still build.
extern "C" uint32_t wx86_child_text(uint32_t h, char* buf, int cap) __attribute__((weak));
// Store text into a system-class child (SetWindowTextA of the Save Game name
// box) -- same file, weak for the same reason.
extern "C" int wx86_child_set_text(uint32_t h, const char* s) __attribute__((weak));
// GDI fill (src/runtime/gdi_text.cpp): paints a rect on a DC-mapped guest
// surface, in that surface's own format. Weak: a test program that links this
// unit alone must still build.
extern "C" int d2_gdi_fill(uint32_t hdc, int x, int y, int w, int h,
                           uint32_t colorref, int haveColor) __attribute__((weak));
// Brush handle -> COLORREF, from the brush table in
// third_party/winx86/src/runtime/win32_shims_gdi32.cpp (again weak).
extern "C" int wx86_gdi_brush_color(uint32_t h, uint32_t* out) __attribute__((weak));
// Window-proc relay guard (win32_shims_user32_d2.cpp), used by DefWindowProcA
// below before it hands WM_DESTROY to the guest window proc.
extern bool relay_proc_ok(uint32_t proc);
// On-screen notice when the guest opens its PC help file (vita_present.cpp).
// Weak: a host test that links this unit alone still builds.
extern "C" void d2vita_help_notice(void) __attribute__((weak));

// ---- USER32 timers: real ones ---------------------------------------------
// EMPIRES' message loop waits on its queue: with no WM_TIMER ever arriving it
// spins on PeekMessageA forever and never reaches its draw path (the console
// run shows exactly that -- one guest block re-entered ~50x/s, no Flip, no
// `alive:` line, black screen). SetTimer used to hand back an id and nothing
// else, so no timer message could ever exist. Each armed timer is tracked here
// and turned into a real WM_TIMER by the shared PeekMessageA shim (the only
// code with access to the queue); the query is extern "C" and weak-checked on
// the other side, so a guest that arms no timer (D2) keeps its old pump.
//
// Revert: delete this block and restore SetTimer's two-line lambda body.
namespace {
struct AoeTimer { uint32_t hwnd, id, periodMs; uint64_t dueMs; };
AoeTimer g_timers[8];
int      g_ntimers     = 0;
int      g_timerLogged = 0;   // TEMP diag counters, see aoe_timer_due
uint64_t dgCalls=0, dgFires=0, dgLastLog=0;
}

// MCI_NOTIFY state (see aoe_mci_poll below and MCI_PLAY in the WINMM shim).
// AoE plays its background MIDI with MCI_PLAY|MCI_NOTIFY and a window handle
// in parms.dwCallback; Windows posts MM_MCINOTIFY when the track ends, and
// the game's WndProc then starts the next track. Both the MCI shims and the
// poll run on the guest thread, so plain state is enough.
static uint32_t g_mciNotifyHwnd = 0, g_mciNotifyDev = 0, g_mciNotifyBase = 0;
static bool     g_mciNotifyArmed = false;

extern "C" int aoe_timer_due(uint32_t* hwnd, uint32_t* id) {
    const uint64_t now = rt_now_us() / 1000ull;
    // At most one synthesized WM_TIMER per 16 ms, whatever period the guest
    // asked for. EMPIRES arms a 1 ms timer; a 1 kHz message stream keeps
    // PeekMessageA answering "a message is waiting" on almost every call, so a
    // guest that drains the queue in a loop never sees it empty and never gets
    // back to its frame code (a real Windows queue would mostly be empty
    // between 1 ms ticks because the loop body is cheaper than 1 ms; ours is
    // refilled from inside the peek itself). 60 Hz is the most a message-driven
    // game can use anyway, and it guarantees an empty queue between ticks.
    static uint64_t lastFire = 0;
    // TEMP diag (delete with the edit): the 2026-12-12 in-game run spun in
    // GetMessageA up to 9000 times a second with an empty queue and received a
    // WM_TIMER only ~0.7/s against an armed 50 ms timer -- so THIS function kept
    // answering "no". These four numbers name why: how many slots are armed,
    // how often it was asked, how often it fired, and how far the nearest
    // deadline is (0 = due now). One line per 5 s, 8 lines per run.
    { ++dgCalls;
      uint64_t near=0; bool have=false;
      for(int i=0;i<g_ntimers;++i){
          const uint64_t left = g_timers[i].dueMs > now ? g_timers[i].dueMs - now : 0ull;
          if(!have || left < near){ near=left; have=true; } }
      static int lines=0;
      if(lines<8 && (!dgLastLog || now-dgLastLog>=5000ull)){ dgLastLog=now; ++lines;
          jpline("timer: sonde appels=%llu feux=%llu armes=%d periode=%ums reste=%llums age-feu=%llums",
                 (unsigned long long)dgCalls,(unsigned long long)dgFires,g_ntimers,
                 g_ntimers?g_timers[0].periodMs:0u,(unsigned long long)near,
                 (unsigned long long)(lastFire?now-lastFire:0ull)); } }
    if (lastFire && now - lastFire < 16ull) return 0;
    for (int i = 0; i < g_ntimers; ++i) {
        if (now < g_timers[i].dueMs) continue;
        g_timers[i].dueMs = now + g_timers[i].periodMs;   // periodic, like SetTimer
        lastFire = now;
        if (hwnd) *hwnd = g_timers[i].hwnd;
        if (id)   *id   = g_timers[i].id;
        ++dgFires;
        return 1;
    }
    return 0;
}

// A play started with MCI_NOTIFY must produce EXACTLY ONE MM_MCINOTIFY.
// Windows ends that play early (STOP/CLOSE, or a new PLAY) and still sends
// MM_MCINOTIFY, with wParam MCI_NOTIFY_ABORTED (4) resp. MCI_NOTIFY_SUPERSEDED
// (2). The game counts pending notifications in its music object (+0x24c):
// every successful notified MCI_PLAY increments it (0x4514cf, 0x451582,
// 0x45177e), and its 0x3b9 handler decrements it before advancing to the next
// track (0x451ae9..0x451b1c). Dropping the notification of a stopped play
// left the count too high: the 2026-12-19 11:58 log started xopen.mid at
// 62 s (count 1), stopped it at 85 s to start xmusic1.mid (count 2), and when
// xmusic1.mid ended at 264 s the notify only brought count 2 -> 1, so the
// next MCI_PLAY never came. One queued notify per armed play keeps the count
// balanced.
static void mci_notify_cancel(uint32_t wp) {
    if (!g_mciNotifyArmed || !g_mciNotifyHwnd) return;
    g_mciNotifyArmed = false;
    g_msgQ.push_back({0x3B9u, wp, g_mciNotifyDev});
    jpline("musique: MM_MCINOTIFY %s (wp=%u hwnd=0x%08x dev=0x%x) : notification en attente soldee",
           wp == 4u ? "annule" : "remplace", wp, g_mciNotifyHwnd, g_mciNotifyDev);
}

// Called from PeekMessageA/GetMessageA (win32_shims_user32_d2.cpp) on the
// guest thread: when the MIDI track started with MCI_NOTIFY has reached its
// natural end, queue the MM_MCINOTIFY that Windows would have sent (wParam
// MCI_NOTIFY_SUCCESSFUL, lParam wDeviceID).
extern "C" void aoe_mci_poll(void) {
    if (!g_mciNotifyArmed || !g_mciNotifyHwnd) return;
    if (midi::end_count() == g_mciNotifyBase) return;
    g_mciNotifyArmed = false;
    g_msgQ.push_back({0x3B9u, 1u, g_mciNotifyDev});   // MM_MCINOTIFY
    jpline("musique: fin de piste -> MM_MCINOTIFY (hwnd=0x%08x dev=0x%x) : le jeu peut enchainer",
           g_mciNotifyHwnd, g_mciNotifyDev);
}

// ICInfo's answer, parsed once: TRUE unless D2_ICINFO=0 (env.txt -> setenv).
static bool icinfo_available(){
    static int v=-1;
    if(v<0){ const char* e=std::getenv("D2_ICINFO"); v=(e&&*e&&std::strcmp(e,"0")==0)?0:1; }
    return v!=0;
}

// DirectPlay HRESULT, and the ONE thing that decides whether AoE's comm layer
// tells its own window that networking failed. Ghidra on the analyzed EXE:
//
//   0x4edab0  FUN_004edab0(hr) = "*** COMM / DP CALL FAILED, Code=%d"
//             E_FAIL        0x80004005 -> "*** GENERIC: Undefined ERROR"
//             E_NOINTERFACE 0x80040002 -> "*** No Interface"
//             both then FUN_004eda60(0x17ac,0), i.e.
//               PostMessageA(hwnd, WM_USER 0x400, 0x17ac, 0)
//                        (0x4eda60 = "COMM: Send msg to window WM_USER")
//
// The 2026-12-09 run dispatched exactly that: `msg=0x400 wp=0x000017ac` at
// 45.00 s, and 0x17ac later surfaced as the process exit code. Which HRESULT
// produced it is not in the log (this shim was silent), so the value is now
// logged once and D2_DPHR=<hex> sweeps it in one run without a rebuild: e.g.
// D2_DPHR=88770027, D2_DPHR=80004005 (default), D2_DPHR=80040002.
static uint32_t dplay_hr(const char* what, uint32_t def){
    uint32_t hr = def;
    if(const char* e=std::getenv("D2_DPHR")) hr = (uint32_t)std::strtoul(e,nullptr,16);
    static int n=0; if(n<4){ ++n;
        char m[160];
        std::snprintf(m,sizeof m,"dplayx: %s -> 0x%08x%s", what, hr,
                      std::getenv("D2_DPHR")?" (D2_DPHR)":" (aucun DirectPlay)");
        wx86_vita_progress_c(m); }
    return hr;
}

void win32_shims_aoe_install(Bridge& br){
    auto REG=[&](const char* dll,const char* name,uint32_t ac,std::function<uint32_t(Cpu&)> fn){
        Shim s; s.argc=ac; s.stdcall_cleanup=true; s.tag=std::string(dll)+"!"+name;
        s.fn=std::move(fn); br.register_shim(dll,name,s); };
    auto REGORD=[&](const char* dll,uint32_t ord,uint32_t ac,std::function<uint32_t(Cpu&)> fn){
        Shim s; s.argc=ac; s.stdcall_cleanup=true; s.tag=std::string(dll)+"!#"+std::to_string(ord);
        s.fn=std::move(fn); br.register_shim_ordinal(dll,ord,s); };

    // ---- IMM32: no IME on the console --------------------------------------
    REG("IMM32.dll","ImmAssociateContext",2,[](Cpu&){ return 0u; });   // no previous HIMC
    REG("IMM32.dll","ImmCreateContext",0,[](Cpu&){ return 0u; });      // no context to hand out
    REG("IMM32.dll","ImmDestroyContext",1,[](Cpu&){ return 0u; });     // FALSE: nothing destroyed
    REG("IMM32.dll","ImmNotifyIME",4,[](Cpu&){ return 0u; });          // FALSE: no IME state changed

    // ---- GDI32: fonts/palettes/regions, on stubbed handles ----------------
    // Disjoint handle ranges: the old 0x88000021/0x88000050/0x87000007 counters
    // ran into the palette handles (88000100..) and the surface DC handles
    // (87000300..), so a DeleteObject freed a palette still in use.
    REG("GDI32.dll","CreateFontIndirectA",1,[](Cpu&){ static uint32_t h=0x88400001u; return h++; });
    REG("GDI32.dll","CreateICA",4,[](Cpu&){ static uint32_t h=0x88600000u; return h++; });
    REG("GDI32.dll","CreateRectRgn",4,[](Cpu&){ static uint32_t h=0x88500000u; return h++; });
    REG("GDI32.dll","GetNearestPaletteIndex",2,[](Cpu&){ return 0u; });   // index 0
    REG("GDI32.dll","GetObjectA",3,[](Cpu&){ return 0u; });              // 0 bytes copied
    // GetPaletteEntries is NOT stubbed here: win32_shims_gdi32.cpp owns it
    // (gdi_read_entries). This file installs AFTER that one, so a stub here
    // would overwrite the real shim -- and it did: the 2026-12-15 16:17 log
    // has no "gdi: GetPaletteEntries" line at all, the guest got 0 entries,
    // and FUN_00406890 built the tooltip colour from uninitialised stack
    // bytes (772160, 000014, ...). Revert: put the stub back.
    REG("GDI32.dll","ResizePalette",2,[](Cpu&){ return 0u; });            // FALSE
    REG("GDI32.dll","SelectClipRgn",2,[](Cpu&){ return 1u; });            // NULLREGION: empty clip, no error
    REG("GDI32.dll","GetTextMetricsA",2,[](Cpu&c)->uint32_t{
        const uint32_t p=c.arg(1); if(!p) return 0u;
        // TEXTMETRICA = 11 LONGs + 4 chars + 5 BYTEs = 53 bytes (56 with
        // padding). Zero it first, then describe a plain 16-pixel font, so a
        // caller never divides by an uninitialized tmHeight.
        uint8_t z[56]={0}; c.write(p,z,sizeof z);
        const uint32_t lv[11]={16,13,3,0,0,6,12,400,0,96,96};
        for(uint32_t i=0;i<11;i++) c.write_u32(p+4u*i,lv[i]);
        // first,last,default,break, italic,underlined,struckout,pitch,charset
        const uint8_t ch[9]={' ','~','?',' ',0,0,0,0x30,0};
        c.write(p+44,ch,sizeof ch);
        return 1u; });

    // ---- KERNEL32: crt / file-mapping remainder ---------------------------
    // GlobalHandle / GlobalReAlloc are real now (win32_shims_memory.cpp).
    REG("KERNEL32.dll","MapViewOfFileEx",6,[](Cpu&){ return 0u; });
    REG("KERNEL32.dll","MulDiv",3,[](Cpu&c)->uint32_t{
        const int64_t n=(int32_t)c.arg(0), num=(int32_t)c.arg(1);
        int64_t den=(int32_t)c.arg(2);
        if(!den) return 0xFFFFFFFFu;                       // Win32: -1 on divide by zero
        int64_t prod=n*num;
        if(den<0){ den=-den; prod=-prod; }
        const int64_t a=prod<0?-prod:prod;
        int64_t q=(a+den/2)/den;                           // round, halfway away from zero
        if(prod<0) q=-q;
        return (uint32_t)(int32_t)q; });
    // OpenFile/_hread/_lclose/_llseek/_lread are real now: registered in
    // src/runtime/kernel32_files.cpp (this unit installs after it and would
    // overwrite them). AoE's BMP loader (0x45c640/0x45c780) needs them.
    REG("KERNEL32.dll","OpenFileMappingA",3,[](Cpu&){ return 0u; });
    REG("KERNEL32.dll","VirtualLock",2,[](Cpu&){ return 1u; });        // TRUE: pages already resident
    REG("KERNEL32.dll","VirtualQueryEx",4,[](Cpu&){ return 0u; });      // 0 bytes: nothing to describe
    REG("KERNEL32.dll","WinExec",2,[](Cpu&){ return 2u; });             // SE_ERR_FNF: no external launch

    // ---- USER32: timers / capture / update region / text ------------------
    REG("USER32.dll","CharUpperA",1,[](Cpu&c)->uint32_t{
        const uint32_t p=c.arg(0);
        if(p<0x10000u) return (uint32_t)(unsigned char)std::toupper((int)(unsigned char)p);   // a char, not a pointer
        for(uint32_t i=0;i<1024u;i++){ uint8_t ch=0; c.read(p+i,&ch,1); if(!ch) break;
            const uint8_t up=(uint8_t)std::toupper((int)ch); if(up!=ch) c.write(p+i,&up,1); }
        return p; });
    // DrawTextA / DrawTextExA now DRAW, and they live in
    // win32_import_remainder.cpp: rt_boot installs this unit BEFORE the other
    // install units, so a registration here would be overwritten there
    // (register_shim keeps the LAST one).
    // FillRect: TRUE was the whole answer before, so every filled rectangle the
    // guest drew on a surface's DC was dropped -- including the campaign
    // screen's selected-row highlight, which the player never saw. The brush's
    // colour is resolved through the GDI unit's brush table (CreateSolidBrush /
    // CreateBrushIndirect / stock brushes) and written into the DC's own pixels.
    REG("USER32.dll","FillRect",3,[](Cpu&c)->uint32_t{
        const uint32_t hdc = c.arg(0), pr = c.arg(1), hbr = c.arg(2);
        int32_t r[4] = {0, 0, 0, 0};
        if (pr) c.read(pr, r, sizeof r);
        uint32_t col = 0;
        const int have = wx86_gdi_brush_color ? wx86_gdi_brush_color(hbr, &col) : 0;
        const int rows = (have && d2_gdi_fill)
                       ? d2_gdi_fill(hdc, r[0], r[1], r[2] - r[0], r[3] - r[1], col, 1) : 0;
        // D2_GDILOG=1: every fill, up to 120. The first eight lines are spent on
        // the loading screens, so the campaign list's own fills never reached
        // the log; those lines are what show whether the guest repaints the
        // selected row (and at which y) after another campaign is clicked.
        static const int wantAll = []{ const char* e = std::getenv("D2_GDILOG");
            return (e && e[0] == '1') ? 1 : 0; }();
        static int n = 0; if (n < (wantAll ? 120 : 8)) { ++n; char m[160]; char cs[16];
            if (have) std::snprintf(cs, sizeof cs, "%06x", col & 0xFFFFFFu);
            else      std::snprintf(cs, sizeof cs, "inconnue");
            std::snprintf(m, sizeof m,
                "gdi: FillRect hdc=0x%08x %d,%d %dx%d pinceau=0x%08x couleur=%s (%d lignes)",
                hdc, r[0], r[1], r[2] - r[0], r[3] - r[1], hbr, cs, rows);
            wx86_vita_progress_c(m); }
        return 1u; });
    REG("USER32.dll","GetCapture",0,[](Cpu&){ return 0u; });    // no window holds the mouse
    REG("USER32.dll","GetCaretBlinkTime",0,[](Cpu&){ return 530u; });   // Win32's own default
    REG("USER32.dll","GetFocus",0,[](Cpu&){ return g_hwnd; });          // same window SetFocus returns
    REG("USER32.dll","GetLastActivePopup",1,[](Cpu&c){ return c.arg(0); });   // the window itself
    REG("USER32.dll","GetUpdateRect",3,[](Cpu&){ return 0u; });   // FALSE: no update region
    // GetWindowTextA: the window itself has no title here, but a system-class
    // child may hold text the guest typed into it (the EDIT box of the New
    // Player screen, see the edit model in win32_shims_user32_d2.cpp). Ask that
    // first; a handle it does not know still answers "empty", as before.
    REG("USER32.dll","GetWindowTextA",3,[](Cpu&c)->uint32_t{
        const uint32_t h=c.arg(0), p=c.arg(1); const int cap=(int)c.arg(2);
        if(p && cap>0){
            char tmp[72]; tmp[0]=0;
            const uint32_t n = wx86_child_text ? wx86_child_text(h,tmp,(int)sizeof tmp) : 0u;
            // LENGTH only, never the text: it answers "did the guest ask the
            // name box, and did it get the typing?" (the blank-player-name
            // question) without copying what the player typed into a log file.
            if(h && h!=g_hwnd){ static int said=0; if(said<12){ ++said; char b[144];
                std::snprintf(b,sizeof b,"edit: GetWindowTextA h=0x%08x -> %u caractere(s)",h,n);
                wx86_vita_progress_c(b); } }
            if(n){ uint32_t k=n; if(k+1u>(uint32_t)cap) k=(uint32_t)cap-1u;
                c.write(p,(const uint8_t*)tmp,k);
                const uint8_t z=0; c.write(p+k,&z,1); return n; }
            const uint8_t z=0; c.write(p,&z,1);
        }
        return 0u; });   // empty title
    // SetWindowTextA: real write into the edit model. The generic winx86 shim
    // (win32_shims_window.cpp) only returns 1, so the Save Game dialog's name
    // box stayed empty when an existing save was clicked, and OK answered
    // "You must enter a name to save the game." instead of overwriting it.
    // This unit installs after winx86, so this registration wins.
    REG("USER32.dll","SetWindowTextA",2,[](Cpu&c)->uint32_t{
        const uint32_t h=c.arg(0);
        if(wx86_child_set_text && h && h!=g_hwnd){
            const std::string t = gread_mb(c, c.arg(1), -1);
            if(wx86_child_set_text(h, t.c_str())) return 1u;
        }
        return 1u; });
    // InvalidateRect: a REAL invalidation (2026-12-13). It used to be a no-op,
    // so the guest never received a WM_PAINT for anything it asked to repaint:
    // `pompe: … paint=0` in every 5 s window of the whole run, against 4594
    // DispatchMessageA calls. EMPIRES refreshes screen CONTENT (the campaign
    // list highlight, the description text beside it, the frame that shows a new
    // selection) on WM_PAINT while the click itself goes through 0x201: the
    // selection moved and the picture did not. Windows coalesces invalidations
    // into ONE pending WM_PAINT, which is what this does -- the queue never
    // holds two, and the guest's own BeginPaint/EndPaint end it. The rectangle
    // is not stored (the guest is asked for the whole surface, as BeginPaint
    // already reports 0,0-screen). D2_INVALIDATE=0 restores the no-op.
    // Revert: put the one-line no-op back.
    REG("USER32.dll","InvalidateRect",3,[](Cpu&c)->uint32_t{
        static const bool on = []{ const char* e=std::getenv("D2_INVALIDATE");
                                   return !(e && e[0]=='0' && e[1]==0); }();
        if(!on) return 1u;
        const uint32_t h=c.arg(0);
        // Pacing floor, 8 ms: the port injects up to ~300 WM_MOUSEMOVE a second
        // and a screen that invalidates on each of them would repaint far faster
        // than any display. Windows spends that rate on its own scanout; here
        // every paint is guest time. The floor is well under one 60 Hz frame, so
        // a repaint caused by a click is never lost.
        const uint64_t now=rt_now_us(); static uint64_t lastMs=0; static uint32_t dropped=0;
        if(lastMs && now-lastMs<(uint64_t)8000){ ++dropped; return 1u; }
        bool pending=false; for(const GMsg& m : g_msgQ) if(m.msg==0x0Fu){ pending=true; break; }
        if(!pending){ lastMs=now; g_msgQ.push_back({0x0Fu,0u,0u});
            static int n=0; if(n<6){ ++n; char b[176];
                std::snprintf(b,sizeof b,"pompe: InvalidateRect(hwnd=0x%08x) -> WM_PAINT en file (lisses=%u)%s",
                              h, dropped, n==6?" (suite muette)":"");
                wx86_vita_progress_c(b); } }
        return 1u; });
    REG("USER32.dll","KillTimer",2,[](Cpu&){ return 1u; });       // TRUE
    REG("USER32.dll","ReleaseCapture",0,[](Cpu&){ return 1u; });
    REG("USER32.dll","SetCapture",1,[](Cpu&){ return 0u; });        // no previous capture
    REG("USER32.dll","SetClassLongA",3,[](Cpu&){ return 0u; });      // previous value 0
    REG("USER32.dll","SetSysColors",3,[](Cpu&){ return 1u; });
    // ---- USER32: real WM_QUIT ---------------------------------------------
    // Exception to this file's "never re-register" rule, and the reason is the
    // registration ORDER: win32_shims_window.cpp (winx86, generic) answers
    // PostQuitMessage with a no-op at rt_boot.cpp:3661, this unit installs at
    // :4054, and register_shim keeps the LAST one -- so the real semantics can
    // only live here, where g_msgQ is reachable. The no-op is not a working
    // implementation for a message-driven guest: EMPIRES' pump (0x039e73b0) is
    //     if (GetMessageA(&msg,...) == 0) return msg.wParam;
    // so a guest that asked to quit kept running until something else ended it,
    // and the exit code it reported came from its stale MSG buffer (the
    // 2026-12-09 run reported 6060 = 0x17ac, a WM_USER comm wParam, instead of
    // the 0 the guest's own quit path passes -- 0x4ea9d5 `push 0`).
    // Revert: delete this block; win32_shims_window's no-op applies again.
    REG("USER32.dll","PostQuitMessage",1,[](Cpu&c)->uint32_t{
        const uint32_t code=c.arg(0);
        bool pending=false; for(const GMsg& m : g_msgQ) if(m.msg==0x12u){ pending=true; break; }
        if(!pending) g_msgQ.push_back({0x12u,code,0u});    // WM_QUIT: one at most, like Windows
        static int n=0; if(n<4){ ++n;
            char m[128];
            std::snprintf(m,sizeof m,"pompe: PostQuitMessage(code=0x%08x) -> WM_QUIT%s",
                          code, pending?" (deja en file)":"");
            wx86_vita_progress_c(m); }
        return 0u; });

    // ---- USER32: real DefWindowProcA(WM_CLOSE) -> WM_DESTROY --------------
    // On Windows DefWindowProcA(hwnd, WM_CLOSE) destroys the window, which
    // sends WM_DESTROY (0x2) to the window proc. EMPIRES' main-menu Exit only
    // calls SendMessageA(hwnd, WM_CLOSE): its WndProc cleans up (Ghidra
    // 0x4ea970 -> 0x4937b0) and then calls DefWindowProcA(hwnd, WM_CLOSE). The
    // generic shim returned 0 without sending WM_DESTROY, so the app's
    // WM_DESTROY handler (Ghidra 0x4ea9b0, vtable+0xf0) never ran,
    // PostQuitMessage was never called, and the game stayed open. The 2026-12-17
    // log has no Exit click; this is the static path from FUN_0042a77f ->
    // FUN_004e9400 -> SendMessageA(0x10) -> FUN_004e9880 (case 0x10).
    // Deliver WM_DESTROY synchronously to the main window proc, as Windows
    // does. Child windows keep the old answer (they have no guest proc).
    // Revert: delete this block; win32_shims_window's no-op returns 0 again.
    REG("USER32.dll","DefWindowProcA",4,[&br](Cpu&c)->uint32_t{
        const uint32_t hwnd=c.arg(0), msg=c.arg(1);
        if(msg==0x0010u && g_wndProc && (hwnd==0 || hwnd==g_hwnd) && relay_proc_ok(g_wndProc)){
            const uint32_t h=hwnd?hwnd:g_hwnd;
            static int n=0; if(n<4){ ++n; char m[128];
                std::snprintf(m,sizeof m,"win: DefWindowProcA(WM_CLOSE) hwnd=0x%08x -> WM_DESTROY",h);
                wx86_vita_progress_c(m); }
            const uint32_t retaddr=c.read_u32(c.reg(R_ESP));
            br.redirect_next(guest_call_stub(c,g_wndProc,h,0x0002u,0u,0u,retaddr));
            return 0u;
        }
        return 0u; });

    REG("USER32.dll","SetTimer",4,[](Cpu&c)->uint32_t{
        // Real bookkeeping: PeekMessageA turns an expired timer into WM_TIMER
        // (see aoe_timer_due above). Eight slots; a ninth is reported once
        // instead of being silently dropped.
        const uint32_t hwnd=c.arg(0), wantId=c.arg(1), period=c.arg(2);
        const uint32_t id = wantId ? wantId : (0x1000u + (uint32_t)g_ntimers);   // keep the caller's id, else fresh
        if(g_ntimers < 8){
            AoeTimer& t = g_timers[g_ntimers++];
            t.hwnd=hwnd; t.id=id; t.periodMs = period ? period : 100u;
            t.dueMs = rt_now_us()/1000ull + t.periodMs;
            if(g_timerLogged < 8){ ++g_timerLogged;                 // TEMP diag, bounded
                jpline("timer: SetTimer hwnd=0x%08x id=0x%x periode=%u ms (armes=%d)",
                       hwnd, id, t.periodMs, g_ntimers); }
        } else { static bool once=false; if(!once){ once=true;
            jpline("timer: SetTimer IGNORE (8 emplacements pris) hwnd=0x%08x id=0x%x", hwnd, id); } }
        return id; });
    REG("USER32.dll","ValidateRect",2,[](Cpu&){ return 1u; });
    // WinHelpA(hwnd, fichier, commande, donnees): the PC game opens its help in
    // the Windows Help viewer (empires.hlp). There is no such viewer on the
    // Vita, so the game's own Help Dialog showed a blank tile. Log the call and
    // put a short notice over the picture instead of leaving it empty.
    REG("USER32.dll","WinHelpA",4,[](Cpu&c)->uint32_t{
        const std::string file = gread_mb(c, c.arg(1), -1);
        const uint32_t cmd = c.arg(2), data = c.arg(3);
        std::string kw;
        if ((cmd == 0x101u || cmd == 0x105u) && data > 0x10000u)   // HELP_KEY / HELP_PARTIALKEY
            kw = gread_mb(c, data, -1);
        jpline("aide: WinHelpA fichier=\"%s\" commande=0x%x mot=\"%s\" -> pas de lecteur WinHelp sur PS Vita (avis a l'ecran)",
               file.c_str(), cmd, kw.c_str());
        if (d2vita_help_notice) d2vita_help_notice();
        return 1u; });

    // ---- WINMM: no MCI, no mixer, no mmio, no multimedia timers -----------
    REG("WINMM.dll","timeSetEvent",6,[](Cpu&){ return 0u; });          // no timer handle
    REG("WINMM.dll","timeKillEvent",1,[](Cpu&){ return 0u; });
    REG("WINMM.dll","mciSendCommandA",4,[](Cpu&c)->uint32_t{
        // ARGUMENT ORDER (this was the music bug): mciSendCommandA(MCIDEVICEID,
        // UINT msg, DWORD_PTR flags, DWORD_PTR param). The old body read arg(2)
        // as the parameter block -- that is the FLAGS -- so every MCI_OPEN
        // logged type="" fichier="" (0x3200 is not a struct).
        //
        // Ghidra on EMPIRES.EXE, FUN_0041f900 (the MIDI branch, case 2):
        //   parms.dwCallback       = 0
        //   parms.wDeviceID        = out
        //   parms.lpstrDeviceType  = 0x20b   <- MCI_OPEN_TYPE_ID: a STRING
        //                                       RESOURCE ID, not a pointer
        //   parms.lpstrElementName = "<root>music<N>.mid"
        //   flags                  = 0x3200  (TYPE|TYPE_ID|ELEMENT)
        // and then MCI_SEEK 0x807, MCI_PLAY 0x806 (dwFrom at parms+4, sent
        // WITHOUT the MCI_FROM bit, so it is read unconditionally here).
        const uint32_t dev=c.arg(0), msg=c.arg(1), flags=c.arg(2), parms=c.arg(3);
        // True between a device-only MCI_OPEN and the next ELEMENT open: the
        // guest is then on its CD-audio path (see MCI_PLAY below).
        static bool g_mciDevOnly = false;
        // ENTRY line, before any work. The 30 s freeze of 0.2.3+56796977b5d2
        // had the guest inside this shim with nothing logged at all, because
        // every MCI line was written AFTER the call it made. A command that
        // never returns now still names itself.
        // D2_MCILOG=<n>: how many MCI lines this run keeps (default 120, 0 = none).
        // The old cap was 12, so the 2026-12-14 20:25 run said nothing at all
        // about the commands that come after the first track starts -- and the
        // player's report ("music plays too long, then gets stuck in a loop and
        // never continues") lives exactly in that blind spot. MCI commands are
        // rare: a few per track change, not per frame.
        static const int cap = []{ const char* e=std::getenv("D2_MCILOG");
                                   int v = e ? std::atoi(e) : 120;
                                   return v < 0 ? 0 : (v > 5000 ? 5000 : v); }();
        { static int ne=0; if(ne<cap){ ++ne;
            char m[160];
            std::snprintf(m,sizeof m,"musique: entree msg=0x%x dev=0x%x flags=0x%x parms=0x%08x",
                          msg, dev, flags, parms);
            jpline("%s", m); } }
        static int n=0;
        switch(msg){
        case 0x803u: {                                   // MCI_OPEN
            // The element name lives at parms+12 ONLY when the flags carry
            // MCI_OPEN_ELEMENT (0x200) or MCI_OPEN_ELEMENT_ID (0x800).
            // EMPIRES also opens the DEVICE alone first: flags 0x3102 =
            // TYPE|TYPE_ID|SHAREABLE|WAIT, no ELEMENT bit. The old code read
            // parms+12 unconditionally, so it turned the guest's stale bytes
            // into a filename -- the 2026-12-09 log has `MCI_OPEN flags=0x3102
            // fichier="àN‚ ¸N‚  " -> 275` twice, and midi::open() built an SMF
            // path out of stack junk (`ux0:data/AOERO/<ordures> illisible`).
            // No file is opened for a device-only open: only wDeviceID.
            const bool hasElem = (flags & 0x200u) || (flags & 0x800u);
            std::string fil;
            if(parms && hasElem){ const uint32_t en=c.read_u32(parms+12);
                if(en>0x10000u) fil=gread_mb(c,en,260); }
            if(!hasElem){
                g_mciDevOnly = true;                     // a CD/sequencer device, no file
                if(parms) c.write_u32(parms+4,1u);        // wDeviceID
                if(n<cap){ ++n; jpline("musique: MCI_OPEN appareil seul flags=0x%x -> 0 (aucun fichier)", flags); }
                return 0u; }
            g_mciDevOnly = false;
            if(fil.empty()){
                if(n<cap){ ++n; jpline("musique: MCI_OPEN flags=0x%x sans nom -> 274", flags); }
                return 274u; }                            // MCIERR_INVALID_DEVICE_NAME
            const uint32_t rc=midi::open(fil.c_str());
            if(!rc && parms) c.write_u32(parms+4,1u);     // wDeviceID
            if(n<cap){ ++n; jpline("musique: MCI_OPEN flags=0x%x fichier=\"%s\" -> %u%s",
                                  flags, fil.c_str(), rc, rc?" (echec)":""); }
            return rc; }
        case 0x806u: {                                   // MCI_PLAY
            // dwFrom IS ONLY VALID WITH MCI_FROM (0x4).
            // The 2026-12-14 21:36 log shows why this matters:
            //   `MCI_PLAY dev=0x1 flags=0x1 depuis=1668445551 ms`
            // flags is MCI_NOTIFY alone, so parms+4 holds no start position --
            // it held the ASCII next to the struct (0x636E6D6F). The port
            // started the song 19 days in, and the end rule then stopped it in
            // the same second. That run had NO MUSIC AT ALL, for this line.
            const bool hasFrom = parms && (flags & 4u);
            const uint32_t from = hasFrom ? c.read_u32(parms+4) : 0u;
            // A new PLAY supersedes any pending notification (MCI_NOTIFY = 1),
            // which still reaches the window (MCI_NOTIFY_SUPERSEDED = 2).
            mci_notify_cancel(2u);
            const uint32_t cbHwnd = (parms && (flags & 1u)) ? c.read_u32(parms) : 0u;
            if(g_mciDevOnly){
                // CD-audio branch of FUN_0041f900 (Ghidra, 2026-12-09): the
                // guest only gets here when *(this+0x104) == 1, the CD-audio
                // backend. It opened the DEVICE (no file), then SET/CUE, then
                // plays with flags 0xd = MCI_NOTIFY|MCI_FROM|MCI_TO -- so
                // dwFrom at parms+4 is a TRACK NUMBER, not a millisecond
                // position (the old log printed `depuis=2 ms` for track 2).
                // The MIDI branch of the same function names its file with
                // `sprintf(buf, "%smusic%d.mid", root, *(this+0x244))` using
                // the SAME index, so track N <-> music<N>.mid: play that file
                // instead of pretending a disc is loaded. Without this the
                // play reports success and makes no sound at all (the 2026-12-09
                // run: `MCI_OPEN appareil seul`, then a PLAY that mixes nothing).
                const uint32_t track = hasFrom ? from : 1u;
                // Rise of Rome expansion tracks are xmusic%d.mid; base tracks
                // can be music%d.mid. Try both before giving up on the disc.
                char path[64];
                std::snprintf(path, sizeof path, "C:\\AOERO\\sound\\xmusic%u.mid",
                              (unsigned)(track ? track : 1u));
                uint32_t rc = midi::open(path);
                if(rc){
                    std::snprintf(path, sizeof path, "C:\\AOERO\\sound\\music%u.mid",
                                  (unsigned)(track ? track : 1u));
                    rc = midi::open(path);
                }
                if(!rc){ midi::play(0u);
                    if(cbHwnd){ g_mciNotifyHwnd=cbHwnd; g_mciNotifyDev=dev;
                                g_mciNotifyBase=midi::end_count(); g_mciNotifyArmed=true; }
                    if(n<cap){ ++n; jpline("musique: MCI_PLAY piste CD %u -> %s", (unsigned)track, path); }
                    return 0u; }
                if(n<cap){ ++n; jpline("musique: MCI_PLAY piste CD %u -> %s introuvable -> 274 (le jeu retombe sur son chemin MIDI)",
                                      (unsigned)track, path); }
                return 274u; }                         // MCIERR_FILE_NOT_FOUND-ish: no disc, no track
            // MCI CONTRACT: without MCI_FROM, PLAY starts AT THE CURRENT
            // POSITION. The 2026-12-14 09:12 log shows the game using exactly
            // that: `MCI_SEEK -> 47159 ms` then `MCI_PLAY flags=0x1`. It had
            // read its own stop point with MCI_STATUS (47159 of 51827) and
            // asked to RESUME there; starting at 0 played the first 47 s
            // again and the track never reached its end, so the game never
            // asked for the next one ("the music does not change").
            // play() clamps a start at/past the end back to 0, so a finished
            // track still replays from the top.
            const uint32_t startAt = hasFrom ? from : midi::position_ms();
            midi::play(startAt);
            if(cbHwnd){ g_mciNotifyHwnd=cbHwnd; g_mciNotifyDev=dev;
                        g_mciNotifyBase=midi::end_count(); g_mciNotifyArmed=true; }
            if(n<cap){ ++n; jpline("musique: MCI_PLAY dev=0x%x flags=0x%x depuis=%u ms%s", dev, flags, startAt,
                                  hasFrom ? "" : " (pas de MCI_FROM -> position courante)"); }
            return 0u; }
        case 0x807u: {                                   // MCI_SEEK
            const uint32_t to = parms ? c.read_u32(parms+4) : 0u;
            mci_notify_cancel(2u);
            midi::play(to); midi::pause(true);
            if(n<cap){ ++n; jpline("musique: MCI_SEEK -> %u ms", to); }
            return 0u; }
        case 0x808u: mci_notify_cancel(4u); midi::stop();  if(n<cap){++n; jpline("musique: MCI_STOP");}  return 0u;
        case 0x809u: midi::pause(true);  return 0u;      // MCI_PAUSE (notification stays pending)
        case 0x80Au: midi::pause(false); return 0u;      // MCI_RESUME
        case 0x814u: {                                   // MCI_STATUS
            // THE GAME POLLS THIS, SO IT MUST ANSWER. The 2026-12-14 20:53 log
            // shows music5.mid reaching `notes=2696/2696` and then staying
            // `joue=1` for the rest of the run: the sequence was over and the
            // port never said so, so the game never started the next track.
            // MCI_STATUS_PARMS: dwCallback, dwReturn, dwItem, dwTrack.
            const uint32_t item = parms ? c.read_u32(parms + 8) : 0u;
            uint32_t val = 0u;
            switch (item) {
            case 0x1u: val = midi::length_ms();   break;              // MCI_STATUS_LENGTH
            case 0x2u: val = midi::position_ms(); break;              // MCI_STATUS_POSITION
            case 0x4u: val = midi::playing() ? 0x20Eu : 0x20Fu; break;// MODE: PLAY / STOP
            case 0x7u: val = midi::loaded() ? 1u : 0u; break;         // MCI_STATUS_READY
            default: break;
            }
            if (parms) c.write_u32(parms + 4, val);
            if (n<cap){ ++n; jpline("musique: MCI_STATUS item=0x%x -> 0x%x (position=%u ms, duree=%u ms)",
                                    item, val, midi::position_ms(), midi::length_ms()); }
            return 0u; }
        case 0x804u: mci_notify_cancel(4u); midi::close(); if(n<cap){++n; jpline("musique: MCI_CLOSE");} return 0u;
        default:
            if(n<cap){ ++n; jpline("musique: MCI cmd=0x%x dev=0x%x flags=0x%x -> 0 (ignoree)",
                                  msg, dev, flags); }
            return 0u;
        } });
    REG("WINMM.dll","mciGetErrorStringA",3,[](Cpu&){ return 0u; });      // FALSE: no text for it
    REG("WINMM.dll","mixerGetNumDevs",0,[](Cpu&){ return 0u; });         // no mixer device
    REG("WINMM.dll","mixerOpen",6,[](Cpu&){ return 6u; });               // MMSYSERR_NODRIVER
    REG("WINMM.dll","mixerClose",1,[](Cpu&){ return 5u; });              // MMSYSERR_INVALHANDLE
    REG("WINMM.dll","mixerGetLineInfoA",3,[](Cpu&){ return 6u; });
    REG("WINMM.dll","mixerGetLineControlsA",3,[](Cpu&){ return 6u; });
    REG("WINMM.dll","mixerGetControlDetailsA",4,[](Cpu&){ return 6u; });
    REG("WINMM.dll","mixerSetControlDetails",3,[](Cpu&){ return 6u; });
    // MMIO: no HMMIO can ever be opened, so every call on one (0) reports
    // "nothing happened" -- 0 bytes, offset 0, no chunk found.
    REG("WINMM.dll","mmioOpenA",3,[](Cpu&){ return 0u; });                // NULL HMMIO
    REG("WINMM.dll","mmioClose",2,[](Cpu&){ return 0u; });
    REG("WINMM.dll","mmioRead",3,[](Cpu&){ return 0u; });
    REG("WINMM.dll","mmioSeek",3,[](Cpu&){ return 0u; });
    REG("WINMM.dll","mmioDescend",4,[](Cpu&){ return 0u; });
    REG("WINMM.dll","mmioAscend",3,[](Cpu&){ return 0u; });
    REG("WINMM.dll","mmioAdvance",3,[](Cpu&){ return 0u; });
    REG("WINMM.dll","mmioGetInfo",3,[](Cpu&){ return 0u; });
    REG("WINMM.dll","mmioSetInfo",3,[](Cpu&){ return 0u; });

    // ---- DPLAYX: imported BY ORDINAL only (DirectPlay 3/5 layout) ---------
    // #1 DirectPlayCreate(pGUID,pDP*,pUnk) -> 3, #2 DirectPlayEnumerateA
    // (cb,lpContext) -> 2, #4 DirectPlayLobbyCreateA(GUID*,lobby*,
    // IUnknown*,void*,DWORD) -> 5. No DirectPlay here: clean NULL on the
    // multiplayer path only.
    REGORD("DPLAYX.dll",1u,3,[](Cpu&){ return dplay_hr("DirectPlayCreate",0u); });     // DP_OK or D2_DPHR
    REGORD("DPLAYX.dll",2u,2,[](Cpu&){ return 0u; });
    // #4 MUST NOT return DP_OK: this shim has no lobby object to hand back.
    // The guest (EMPIRES 0x03a07a2f) trusts the HRESULT and calls
    // lobby->vtable[0] straight away; DP_OK with *ppv untouched left that
    // pointer NULL, and the NULL deref did NOT fault, because guest page 0 is
    // the TIB: [0] is TIB.ExceptionList, [ExceptionList] the previous SEH
    // record, so the "virtual call" jumped into the stack. Run 4 died there —
    // NOBLOCK/ABORT at 0x0e5feafd, main-exit=0xc0000005. E_FAIL makes the
    // guest take its own "no DirectPlay" branch (0x507a15 -> 0x4a4dac).
    REGORD("DPLAYX.dll",4u,5,[](Cpu&){ return dplay_hr("DirectPlayLobbyCreateA",0x80004005u); });   // E_FAIL

    // ---- MSVFW32: MCI window (video) --------------------------------------
    // EMPIRES calls MCIWndCreateA **cdecl**, not stdcall: 0x4c6c46 `call
    // 0x5194be` is followed by `add esp,0x10` (0x4c6c4b), i.e. the GUEST pops
    // the four arguments. Registering it stdcall made the port pop them too,
    // so ESP came out 16 bytes high and the caller's own frame teardown
    // (0x4c6d84 `add esp,0x114; ret 8`) read a caller-frame word instead of
    // the return address: run 5 jumped to 0x0e5fe427 (stack data) and died in
    // NOBLOCK/ABORT. One call site exists in the whole EXE, so this is exact.
    //
    // The window is no longer faked away: avi_player.cpp decodes the file
    // (Indeo 3.2, the only codec these AVIs use) and presents it; the guest's
    // MCIWNDM_PLAYFROM and its notification proc are handled by the USER32
    // interceptors. Returning 0 here, as 0.2.3 did, is what made every intro a
    // silent no-op.
    {
        auto REGCDECL=[&](const char* dll,const char* name,uint32_t ac,std::function<uint32_t(Cpu&)> fn){
            Shim s; s.argc=ac; s.stdcall_cleanup=false; s.tag=std::string(dll)+"!"+name;
            s.fn=std::move(fn); br.register_shim(dll,name,s); };
        REGCDECL("MSVFW32.dll","MCIWndCreateA",4,[](Cpu&c)->uint32_t{
            const std::string file=gread_mb(c,c.arg(3),-1);
            return avi_create(file.c_str()); });
    }

    // ---- MSVFW32: ICInfo (video-compressor probe) -------------------------
    // EMPIRES.EXE (the 2011 / 249-import build) added exactly one MSVFW32
    // import over EMPIRES.EXE.old: ICInfo. It is asked ONCE, while the
    // window/subsystem is still being created, and the BOOL is cached in a
    // global; the ICINFO struct it fills is never read back (the EXE imports
    // neither ICOpen nor ICDecompress — the decoder only ever runs behind
    // MCIWndCreateA, i.e. in avi_player.cpp here):
    //
    //   0x48c3c3  call CreateWindowExA           ; the 1x1 'STATIC' child
    //   0x48c3c9  lea  ecx,[ebp-0x7b4]           ; &icinfo, at the frame base
    //   0x48c3d5  push ecx
    //   0x48c3d6  push 0x31347669                ; "iv41" fccHandler
    //   0x48c3db  push 0x63646976                ; "vidc" fccType
    //   0x48c3e0  call 0x534d14                  ; jmp [MSVFW32!ICInfo]
    //   0x48c3ec  mov  ds:0x564ef4,eax           ; cached...
    //
    // ...and its single reader, once per movie request:
    //
    //   0x48dff9  mov  eax,ds:0x564ef4
    //   0x48dffe  test eax,eax
    //   0x48e000  je   0x48e18d                  ; FALSE -> skip the movie
    //   0x48e03a  call 0x534d1a                  ; MCIWndCreateA (only call site)
    //
    // So the return value is not a codec capability query, it is the guest's
    // "movies may play" switch. TRUE is both honest (this port does play the
    // shipped AVIs, through avi_player) and what a Windows box with a video
    // codec installed reported; playback stays gated per file anyway, because
    // avi_create() returns 0 for an AVI it cannot parse and the guest checks
    // that at 0x48e042/0x48e048. D2_ICINFO=0 forces FALSE (no video at all)
    // for a one-run A/B without a rebuild.
    REG("MSVFW32.dll","ICInfo",3,[](Cpu&c)->uint32_t{
        const uint32_t fccType=c.arg(0), fccHandler=c.arg(1), p=c.arg(2);
        // ICINFO is 568 (0x238) bytes and the call site reserves exactly that:
        // the frame is `sub esp,0x7a8` (0x48c258) with the SEH trio and the
        // ebx/esi/edi pushes kept *below* ebp-0x7b4, and the next local it
        // reuses is lea ecx,[ebp-0x57c] (0x48c657) = icinfo+0x238.
        uint8_t ic[0x238]={0};
        auto w32=[&](int o,uint32_t v){ for(int i=0;i<4;i++) ic[o+i]=(uint8_t)(v>>(8*i)); };
        auto wsz=[&](int o,const char* s){ for(int i=0;s[i]&&i<127;i++) ic[o+2*i]=(uint8_t)s[i]; };
        w32(0,0x238u);          // dwSize
        w32(4,fccType);         // fccType
        w32(8,fccHandler);      // fccHandler
        w32(16,0x00010000u);    // dwVersion 1.0   (never read by this guest)
        w32(20,0x00000104u);    // dwVersionICM = ICVERSION
        wsz(24,"D2Vita AVI");                  // szName[16]
        wsz(56,"Indeo 3 via avi_player");      // szDescription[128]
        // szDriver[128] stays empty: no .DRV exists, the decoder is in-process.
        if(p) c.write(p,ic,sizeof ic);
        const bool yes=icinfo_available();
        char m[128];
        std::snprintf(m,sizeof m,"msvfw32: ICInfo(%c%c%c%c,%c%c%c%c,&%08x) -> %u%s",
            (char)fccType,(char)(fccType>>8),(char)(fccType>>16),(char)(fccType>>24),
            (char)fccHandler,(char)(fccHandler>>8),(char)(fccHandler>>16),(char)(fccHandler>>24),
            p, yes?1u:0u, yes?"":" (D2_ICINFO=0)");
        wx86_vita_progress_c(m);
        return yes?1u:0u; });

    // ---- OLE32: no COM apartment, no DirectPlay object --------------------
    // EMPIRES.EXE (AoE Gold) probes DirectPlay from the same startup DirectX
    // probe that resolves DInputCreate/DDrawCreate:
    //
    //   0x45770e  push 0                          ; CoInitialize(NULL)
    //   0x457716  call [OLE32!CoInitialize]
    //   0x457731  call [OLE32!CoCreateInstance]   ; CLSID_DirectPlay
    //                                             ;   {D1EB6D20-8923-11D0-9D97-00A0C90A43CB}
    //                                             ; IID_IDirectPlay3A
    //                                             ;   {133EFE40-32DC-11D0-9CFB-00A0C90A43CB}
    //   0x457737  test eax,eax / jge 0x457754     ; HRESULT < 0 -> no DirectPlay
    //   0x457743  call [OLE32!CoUninitialize]
    //
    // The guest handles the failure itself: it uninitialises, returns, and the
    // game goes on without multiplayer. REGDB_E_CLASSNOTREG is therefore the
    // honest answer -- there is no DirectPlay object to hand out here -- and
    // not a fabricated success. It is also the SAFE one: a fake S_OK would
    // send the guest on to call vtable slots of a NULL object.
    REG("OLE32.dll","CoInitialize",1,[](Cpu&){ return 0u; });      // S_OK: nothing to initialise
    REG("OLE32.dll","CoUninitialize",0,[](Cpu&){ return 0u; });
    REG("OLE32.dll","CoCreateInstance",5,[](Cpu&c)->uint32_t{
        const uint32_t ppv=c.arg(4);
        if(ppv) c.write_u32(ppv,0);                                // *ppvObj stays NULL on failure
        static int logged=0;
        if(!logged){ logged=1;
            char m[128];
            std::snprintf(m,sizeof m,"ole32: CoCreateInstance(clsid=%08x iid=%08x) -> REGDB_E_CLASSNOTREG",
                c.arg(0)?c.read_u32(c.arg(0)):0u, c.arg(3)?c.read_u32(c.arg(3)):0u);
            wx86_vita_progress_c(m); }
        return 0x80040154u; });                                    // REGDB_E_CLASSNOTREG

    // ---- VERSION: ANSI twins ---------------------------------------------
    // EMPIRES.EXE imports only the -A forms (the -W set is registered for D2
    // by win32_shims_version_install). Its single call site is the dplayx.dll
    // version probe, inside the same DirectX probe:
    //
    //   0x457a7a  push "dplayx.dll"
    //   0x457a7f  call [VERSION!GetFileVersionInfoSizeA]
    //   0x457a84  test eax,eax / jnz ...   ; FALSE -> GetLastError, "no version"
    //   0x457ab3  push "dplayx.dll"
    //   0x457ab8  call [VERSION!GetFileVersionInfoA]
    //
    // There is no dplayx.dll on this platform, so a NULL handle and 0 bytes is
    // exactly what Windows reports for a missing file (ERROR_FILE_NOT_FOUND);
    // the guest already takes that path. Nothing is left uninitalised: the
    // out handle is zeroed and lpvData is never written on failure.
    REG("VERSION.dll","GetFileVersionInfoSizeA",2,[](Cpu&c)->uint32_t{
        const uint32_t h=c.arg(1); if(h) c.write_u32(h,0);
        static int logged=0;
        if(!logged){ logged=1;
            const std::string n=gread_mb(c,c.arg(0),-1);
            char m[112];
            std::snprintf(m,sizeof m,"version: GetFileVersionInfoSizeA(\"%s\") -> 0 (no such file)", n.c_str());
            wx86_vita_progress_c(m); }
        return 0u; });
    REG("VERSION.dll","GetFileVersionInfoA",4,[](Cpu&){ return 0u; });

    // ---- KERNEL32: no DBCS code page --------------------------------------
    // Two call sites, both text handling: 0x004ed29f (text-field parser, sets a
    // global and calls through [0x7e1814] when it sees a lead byte) and
    // 0x00510770 (char-length helper: TRUE -> 2 bytes, else 0xA1..0xDF -> 1).
    // The console has no double-byte code page, so "not a lead byte" is the
    // correct answer and both callers stay on the single-byte path.
    REG("KERNEL32.dll","IsDBCSLeadByte",1,[](Cpu&){ return 0u; });
}
