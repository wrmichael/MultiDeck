// What the screen shows and what it can ask for. launcher.cpp is the board side; the PC preview
// (test/ui_sim.cpp) has its own versions of these functions.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace md {

struct Entry {
    std::string path;          // file on the card ("" = only on the board)
    std::string file;          // its name, for the screen
    std::string title;         // from <name>.txt, else the project name, else the file name
    std::string desc;          // from <name>.txt (lines after the first)
    std::string project, version, idf, built;
    std::string sha;           // the image's SHA-256, hex ("" if the image carries none)
    uint32_t fileSize = 0, appLen = 0;
    uint32_t appOffset = 0;
    bool merged = false;
    int slot = -1;             // 0 / 1: this exact image is already in app slot ota_0 / ota_1
    bool last = false;         // the one started last time
    std::string problem;       // not empty: it cannot be started here, and why
    std::string warning;       // can be started, but note this
};

struct Catalog {
    bool sdOk = false;
    std::string sdInfo;        // "SD32G, 31.9 GB" or why there is no card
    std::string dir;           // the folder that was searched
    uint64_t sdTotal = 0, sdFree = 0;
    std::vector<Entry> entries;
};

// Reads the card and the two app slots. Takes a moment (headers of every file; the slots are hashed once
// per start). remount: look for the card again first (Rescan); not while an upload is being written.
void scan(Catalog& out, bool remount = true);

// The web page changed the card (upload, delete, name): the screen lists it again.
uint32_t catalogVersion();
void catalogChanged();
// An upload is being written to the card: no re-mount meanwhile.
void cardBusy(bool busy);
bool isCardBusy();
// A firmware is being copied / started.
bool launching();
// "Start" on the web page: the screen takes it (by file name, or "slot:0" / "slot:1" for firmware
// that is only on the board) and starts it as if tapped.
void requestStart(const std::string& file);
bool takeStartRequest(std::string& file);

// The colour the panel shows by itself while the chip restarts (no picture, backlight on). Painted over the
// whole screen just before MultiDeck restarts into a firmware, so the restart does not flash. Tuned on the
// web page (a preview paints it on the board), kept in NVS ("multideck" / "idlecolor"), shared with any
// firmware on the board that wants to do the same.
uint32_t idleColor();
void setIdleColor(uint32_t rgb);
void requestColorPreview(uint32_t rgb);
bool takeColorPreview(uint32_t& rgb);

// Wi-Fi, for the screen (net.cpp on the board)
struct NetInfo {
    bool up = false;                      // the Wi-Fi chip answered
    std::string apSsid, apPass, apIp;     // the board's own hotspot
    std::string staSsid, staState, staIp, staReason;   // the home network ("" = none set)
    std::string source;                   // where the home network came from
};
NetInfo netInfo();

// Starts the chosen firmware in the background: copies it into a slot unless it is already there,
// selects it and restarts. Watch progress().
bool launch(const Entry& e);

struct Progress {
    enum Phase { Idle, Erasing, Copying, Checking, Starting, Failed } phase = Idle;
    int percent = 0;
    std::string message;
};
Progress progress();

// The words on the screen for "how to get back here".
const char* returnHint();
std::string fwVersion();
std::string fwBuilt();       // "Dec 10 2026 21:40": tells builds apart when the version number stays the same

}  // namespace md
