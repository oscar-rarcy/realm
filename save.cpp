#include "realm.h"
#include <cstdio>
#include <cstdint>
#include <type_traits>
#include "simstate.h"

// Save/load: simple binary dump of the game struct. Skips transient state
// (projectiles, status text, cursor) and rebuilds derived caches on load.
//
// Stability checks:
//   - Magic bytes "RLM2" identify the file
//   - Version number — saves from older versions are rejected
//   - Map dimensions stored in header — refuses load if MAP_W/MAP_H changed
//   - Atomic write: writes to .tmp first, then renames over the target
//   - Sanity caps: rejects absurd entity counts or vector lengths
//   - Skips garbage corrupt files via fread return-value checks

static constexpr char MAGIC[4] = {'R','L','M','2'};
static constexpr int  SAVE_VERSION = 19; // v19: attackNotifyCd left the sim (UI throttle). v18: body via simstate.h visitors (no struct padding). v17: weather fronts/wind/drought/flood, Tile.seasonal, Player.hearthsCold, Entity.burnTicks
static constexpr int  MAX_ENTITIES = 100000;
static constexpr int  MAX_VEC_LEN  = 50000;

// Header IO. The body (scalars, players, map, entities) goes through the
// visitors in simstate.h — the same list the desync hash walks.
template<typename T> static void wr(FILE* f, const T& v) { fwrite(&v, sizeof(T), 1, f); }
template<typename T> static bool rd(FILE* f, T& v)        { return fread(&v, sizeof(T), 1, f) == 1; }

// Writer: appends every visited field to one buffer (one fwrite at the end).
struct SaveWriter {
    std::vector<unsigned char> buf;
    void bytes(const void* p, size_t n) {
        const unsigned char* c = (const unsigned char*)p;
        buf.insert(buf.end(), c, c + n);
    }
    template<class T> void operator()(const T& v) {
        static_assert(std::is_trivially_copyable<T>::value, "sim state must be POD");
        bytes(&v, sizeof(T));
    }
    template<class T> void local(const T& v) { (*this)(v); }
    template<class T> void vec(const std::vector<T>& v) {
        int32_t n = (int32_t)v.size(); (*this)(n);
        if (n) bytes(v.data(), sizeof(T) * n);
    }
    void entityCount(const std::vector<Entity>& es) { int32_t n = (int32_t)es.size(); (*this)(n); }
};

// Reader: walks the file image; any short read or insane length sets `bad`
// and every later read becomes a no-op, so the caller checks once.
struct SaveReader {
    const unsigned char* p; const unsigned char* end; bool bad = false;
    bool bytes(void* dst, size_t n) {
        if (bad || (size_t)(end - p) < n) { bad = true; return false; }
        memcpy(dst, p, n); p += n; return true;
    }
    template<class T> void operator()(T& v) { bytes(&v, sizeof(T)); }
    template<class T> void local(T& v) { (*this)(v); }
    template<class T> void vec(std::vector<T>& v) {
        int32_t n = 0; (*this)(n);
        if (bad || n < 0 || n > MAX_VEC_LEN) { bad = true; v.clear(); return; }
        v.resize(n);
        if (n) bytes(v.data(), sizeof(T) * n);
    }
    void entityCount(std::vector<Entity>& es) {
        int32_t n = 0; (*this)(n);
        if (bad || n < 0 || n > MAX_ENTITIES) { bad = true; n = 0; }
        es.clear();
        es.reserve(std::max(8192, n + 1024));
        es.resize(n);
    }
};

// Move src over dst. POSIX rename() replaces atomically; Windows rename()
// refuses when dst exists — so every save to a used slot used to fail there.
// On Windows: park the old save as .bak, move the new one in, then drop the
// .bak (if the middle step fails, the old save is put back).
static bool replaceFile(const char* src, const char* dst) {
#ifdef _WIN32
    char bak[512];
    snprintf(bak, sizeof(bak), "%s.bak", dst);
    remove(bak);
    bool hadOld = (rename(dst, bak) == 0);
    if (rename(src, dst) != 0) {
        if (hadOld) rename(bak, dst);
        return false;
    }
    if (hadOld) remove(bak);
    return true;
#else
    return rename(src, dst) == 0;
#endif
}

// Canonical slot file path (1-based). One source of truth for the F-keys,
// the visual menu, and peekSave.
void saveSlotPath(int slot, char* buf, int n) {
    snprintf(buf, n, "realm-slot%d.sav", slot);
}

// Read just enough of a save to summarise it for the Save/Load menu: the
// header (magic/version/dims/timestamp) plus the first four game scalars,
// which carry the in-game clock. Never touches the big map/entity blocks.
// Returns false for a missing, wrong-version, or corrupt file (shown "empty").
bool peekSave(const char* path, SaveSlotInfo& out) {
    out = SaveSlotInfo{};
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, MAGIC, 4) != 0) { fclose(f); return false; }
    int ver;
    if (!rd(f, ver) || ver != SAVE_VERSION) { fclose(f); return false; }
    int32_t mapW, mapH, maxPlayers;
    if (!rd(f, mapW) || !rd(f, mapH) || !rd(f, maxPlayers)) { fclose(f); return false; }
    if (mapW != MAP_W || mapH != MAP_H || maxPlayers != MAX_PLAYERS) { fclose(f); return false; }
    int64_t saveTime;
    if (!rd(f, saveTime)) { fclose(f); return false; }
    int nextId, tick, year; float dayPhase, seasonPhase;   // same order as saveGame
    if (!rd(f, nextId) || !rd(f, tick) || !rd(f, dayPhase) || !rd(f, seasonPhase) || !rd(f, year)) { fclose(f); return false; }
    fclose(f);
    out.used     = true;
    out.saveTime = (long long)saveTime;
    out.season   = ((int)seasonPhase % 4 + 4) % 4;
    out.year     = std::max(1, year);
    return true;
}

bool saveGame(const char* path) {
    // Atomic save: write to .tmp, then rename. If anything fails partway,
    // the existing save file is untouched.
    char tmpPath[512];
    snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);

    FILE* f = fopen(tmpPath, "wb");
    if (!f) return false;

    // ----- HEADER -----
    fwrite(MAGIC, 1, 4, f);
    wr(f, SAVE_VERSION);
    // Map dimensions: loader refuses to read into the wrong-sized array.
    int32_t mapW = MAP_W, mapH = MAP_H, maxPlayers = MAX_PLAYERS;
    wr(f, mapW); wr(f, mapH); wr(f, maxPlayers);
    // Save timestamp for any future load-menu use.
    int64_t now = (int64_t)time(nullptr);
    wr(f, now);

    // ----- BODY: scalars, players, map, entities (simstate.h) -----
    SaveWriter w;
    w.buf.reserve(sizeof(g.map) + g.entities.size() * 320 + 4096);
    visitSim(w, false);
    fwrite(w.buf.data(), 1, w.buf.size(), f);

    // Check the stream is healthy before committing.
    if (ferror(f)) { fclose(f); remove(tmpPath); return false; }
    if (fclose(f) != 0) { remove(tmpPath); return false; }

    // Atomic rename. On the failure path the user keeps their last good save.
    if (!replaceFile(tmpPath, path)) { remove(tmpPath); return false; }
    platformPersistFiles();   // browser build: flush MEMFS down to IndexedDB
    return true;
}

bool loadGame(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;

    // ----- HEADER VALIDATION -----
    char magic[4];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, MAGIC, 4) != 0) { fclose(f); return false; }
    int ver;
    if (!rd(f, ver) || ver != SAVE_VERSION) { fclose(f); return false; }
    int32_t mapW, mapH, maxPlayers;
    if (!rd(f, mapW) || !rd(f, mapH) || !rd(f, maxPlayers)) { fclose(f); return false; }
    if (mapW != MAP_W || mapH != MAP_H || maxPlayers != MAX_PLAYERS) { fclose(f); return false; }
    int64_t saveTime;
    if (!rd(f, saveTime)) { fclose(f); return false; }

    // ----- BODY (simstate.h). Read the rest of the file into memory and
    // decode it into a scratch copy first, so a truncated or corrupt save
    // leaves the running game untouched.
    std::vector<unsigned char> img;
    {
        unsigned char chunk[65536]; size_t n;
        while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0) img.insert(img.end(), chunk, chunk + n);
    }
    fclose(f);
    static Game backup;   // scratch only (overwritten every load) — static keeps the big map off the stack
    backup = g;
    SaveReader r{img.data(), img.data() + img.size()};
    visitSim(r, false);
    if (r.bad) { g = backup; return false; }

    // Re-derive the battlefield name from the persisted seed/layout/climate.
    g.mapName = makeMapName(g.simSeed, g.layoutChoice, g.biomeChoice);
    // Commands queued against the pre-load world would mis-target ids in
    // the loaded one. The queue is transient, never saved — just drop it.
    g.pendingCmds.clear();

    // Wipe transient state and rebuild derived caches.
    g.projectiles.clear();
    g.selectedId = -1; g.selectedIds.clear();
    for (int i = 0; i < 9; i++) g.controlGroups[i].clear();
    g.mode = M_NORMAL;
    g.statusMsg.clear(); g.statusTimer = 0;
    g.alarmMsgTick = 0; g.frozeMsgYear = -1;
    g.buildPending = E_NONE;
    g.dragging = false;
    g.groupAssignPending = false;
    g.returnToMenu = false;
    resetDetectMapCache();
    aiResetCaches();
    applyTeamColors();   // re-skin owner pairs from the loaded g.playerColor
    for (int p = 0; p < MAX_PLAYERS; p++) updateSupply(p);
    updateFog();
    return true;
}
