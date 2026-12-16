#include "realm.h"

// ============================================================
// WEATHER — fronts, forecasts, wind, fire, floods, drought.
//
// Everything here that touches game state is SIM STATE: every roll goes
// through simRand(), every field lives in Game/Player/Tile/Entity and is
// saved + hashed. The only thing derived on the fly is weatherClimate(),
// which reads the per-tile biome (fixed at mapgen, so identical everywhere).
//
// The model: the sky runs as a queue of one. g.weather is what's overhead,
// g.nextWeather is the front already rolled and on its way, g.weatherTimer
// counts down to its arrival. Because the next front is known in advance,
// a player with a church or watchtower can read it off the horizon
// (forecastLead) — weather becomes something you plan around, not a dice
// roll that lands on you. Dawn fog is the one exception: it rises at
// daybreak and burns off by mid-morning, outside the front queue.
// ============================================================

static const char* const kWeatherNames[] = {
    "Clear", "Rain", "Storm", "Snow", "Fog", "Sandstorm", "Blizzard"
};

const char* weatherName(int w) {
    if (w < 0 || w > W_BLIZZARD) return "?";
    return kWeatherNames[w];
}

// The map's broad weather character: the climate family that covers the
// biggest share of the land. Mixed-band maps usually come out temperate.
int weatherClimate() {
    int arid = 0, cold = 0, damp = 0, total = 0;
    for (int y = 0; y < MAP_H; y++) for (int x = 0; x < MAP_W; x++) {
        Terrain t = g.map[y][x].terrain;
        if (t == T_WATER || t == T_FISH) continue;   // the sea has no say
        total++;
        switch (g.map[y][x].biome) {
            case B_DESERT: case B_STEPPE: arid++; break;
            case B_SNOW:                  cold++; break;
            case B_SWAMP:  case B_MOOR:   damp++; break;
            default: break;
        }
    }
    if (total == 0) return WC_TEMPERATE;
    int best = std::max(arid, std::max(cold, damp));
    if (best * 100 < total * 40) return WC_TEMPERATE;
    if (best == arid) return WC_ARID;
    if (best == cold) return WC_COLD;
    return WC_DAMP;
}

bool weatherWet() { return g.weather == W_RAIN || g.weather == W_STORM; }

bool weatherBlinding() {
    return g.weather == W_STORM || g.weather == W_FOG
        || g.weather == W_SANDSTORM || g.weather == W_BLIZZARD;
}

int weatherSightPen() {
    switch (g.weather) {
        case W_RAIN: case W_SNOW:                       return 1;
        case W_STORM:                                   return 2;
        case W_FOG: case W_SANDSTORM: case W_BLIZZARD:  return 3;
        default:                                        return 0;
    }
}

// How far ahead a player can read the sky. Churches keep the almanac (and
// a bell-tower view); towers and castles watch the horizon. Unfinished
// scaffolds don't count.
int forecastLead(int player) {
    if (player < 0 || player >= MAX_PLAYERS) return 0;
    int lead = 0;
    for (auto& e : g.entities) {
        if (!e.alive || e.owner != player || e.underConstruction) continue;
        if (e.type == E_CHURCH) lead = std::max(lead, 600);
        else if (e.type == E_TOWER || e.type == E_CASTLE) lead = std::max(lead, 300);
    }
    return lead;
}

// ------------------------------------------------------------
// Fronts
// ------------------------------------------------------------
static bool lateAutumn() { return getSeason() == AUTUMN && getSeasonProgress() > 0.5f; }

// A state the season can't hold is coerced to one it can: rain freezes to
// snow in winter, snow melts away outside winter/late autumn, sandstorms
// only blow when the ground is dry.
static int seasonCoerce(int w) {
    Season s = getSeason();
    if (s == WINTER) {
        if (w == W_RAIN)  return W_SNOW;
        if (w == W_STORM) return (weatherClimate() == WC_COLD || g.winterSeverity == 2) ? W_BLIZZARD : W_SNOW;
        if (w == W_SANDSTORM) return W_CLEAR;
    } else if (!lateAutumn()) {
        if (w == W_SNOW || w == W_BLIZZARD) return W_CLEAR;
    }
    if (s != WINTER && w == W_BLIZZARD) return W_SNOW;
    return w;
}

// Roll the front that follows `cur`.
static int rollFront(int cur) {
    Season s = getSeason();
    int clim = weatherClimate();
    int roll = simRand() % 100;
    bool harshWinter = (clim == WC_COLD || g.winterSeverity == 2);

    if (cur != W_CLEAR && cur != W_FOG) {
        // A front usually blows through; sometimes it worsens or eases.
        if (cur == W_SANDSTORM) return (roll < 75) ? W_CLEAR : W_SANDSTORM;
        if (roll < 60) return W_CLEAR;
        if (cur == W_RAIN  && roll < 75) return W_STORM;
        if (cur == W_STORM && roll < 80) return W_RAIN;
        if (cur == W_SNOW  && harshWinter && roll < 80) return W_BLIZZARD;
        if (cur == W_BLIZZARD && roll < 90) return W_SNOW;
        return cur;
    }

    // From clear skies: what blows in depends on season, climate, drought.
    int storm = 0, rain = 0, snow = 0, sand = 0, blizz = 0;
    if (s == WINTER) {
        snow  = (clim == WC_COLD) ? 50 : (clim == WC_ARID) ? 20 : 40;
        blizz = harshWinter ? 10 : 0;
    } else if (lateAutumn()) {
        float late = (getSeasonProgress() - 0.5f) * 2.0f;   // 0 -> 1 across late autumn
        storm = (int)(15 * (1.0f - late));
        rain  = (int)(50 * (1.0f - late * 0.6f)) - storm;
        snow  = (int)(late * 30);
    } else {
        // Spring is the wet season (mud: siege crawls); summer is dry
        // campaign weather; early autumn turns wet again.
        storm = (s == AUTUMN) ? 15 : (s == SPRING) ? 12 : 5;
        rain  = ((s == AUTUMN) ? 50 : (s == SPRING) ? 55 : 15) - storm;
    }
    switch (clim) {
        case WC_ARID:
            // Dry lands: little rain; their storms are walls of grit.
            if (s != WINTER) sand = (s == SUMMER) ? 15 : 8;
            rain /= 4; storm /= 3;
            break;
        case WC_DAMP:
            rain = rain * 13 / 10;
            break;
        case WC_COLD:
            if (s == SPRING && getSeasonProgress() < 0.3f) snow += 15;   // late snows
            break;
        default: break;
    }
    if (g.drought) { rain /= 2; storm /= 2; }

    int acc = 0;
    if (roll < (acc += blizz)) return W_BLIZZARD;
    if (roll < (acc += storm)) return W_STORM;
    if (roll < (acc += sand))  return W_SANDSTORM;
    if (roll < (acc += rain))  return W_RAIN;
    if (roll < (acc += snow))  return W_SNOW;
    return W_CLEAR;
}

static int frontDuration(int w) {
    switch (w) {
        case W_CLEAR:     return 400 + simRand() % 800;
        case W_SANDSTORM: return 200 + simRand() % 400;
        case W_BLIZZARD:  return 200 + simRand() % 300;
        default:          return 300 + simRand() % 600;
    }
}

// The wind veers now and then; storms bring gales, fog brings calm.
static void shiftWind() {
    if (simRand() % 3 == 0) g.windDir = (g.windDir + ((simRand() % 2) ? 1 : 7)) % 8;
    switch (g.weather) {
        case W_STORM: case W_SANDSTORM: case W_BLIZZARD: g.windStr = 2; break;
        case W_FOG:                                      g.windStr = 0; break;
        case W_RAIN: case W_SNOW: g.windStr = (simRand() % 3 == 0) ? 2 : 1; break;
        default: { static const int k[4] = {0, 1, 1, 2}; g.windStr = k[simRand() % 4]; break; }
    }
}

static void announceWeather() {
    switch (g.weather) {
        case W_RAIN:      notifyAll("Rain begins."); break;
        case W_STORM:     notifyAll("A storm rolls in! Lightning stalks the rooftops."); break;
        case W_SNOW:      notifyAll("Snow begins to fall."); break;
        case W_FOG:       notifyAll("Mist rises off the water — sentries see nothing past their pikes."); break;
        case W_SANDSTORM: notifyAll("A sandstorm! Grit blinds the lookouts; arrows fall short."); break;
        case W_BLIZZARD:  notifyAll("BLIZZARD! A whiteout — troops in the open will freeze."); break;
        default:          notifyAll("The skies clear."); break;
    }
}

void initWeather() {
    g.weather = W_CLEAR;
    g.windDir = simRand() % 8;
    g.windStr = 1;
    g.dryTicks = 0; g.drought = 0; g.flooded = 0;
    g.lastFogRoll = -DAY_LENGTH;
    g.nextWeather = seasonCoerce(rollFront(W_CLEAR));
    g.weatherTimer = frontDuration(W_CLEAR);
}

// Mud from the rain, drying under clear skies (or freezing over).
static void tickGround() {
    if (g.tick % 50 != 0) return;
    if (weatherWet()) {
        int hits = (g.weather == W_STORM) ? 60 : 30;
        for (int i = 0; i < hits; i++) {
            int x = simRand() % MAP_W, y = simRand() % MAP_H;
            Tile& t = g.map[y][x];
            if (t.terrain == T_GRASS || t.terrain == T_MEADOW
             || t.terrain == T_DIRT  || t.terrain == T_TALL_GRASS)
                t.terrain = T_MUD;
        }
    } else {
        // Sun and wind dry the mud; a sandstorm scours it dry twice as fast.
        int checks = (g.weather == W_SANDSTORM) ? 80 : 40;
        for (int i = 0; i < checks; i++) {
            int x = simRand() % MAP_W, y = simRand() % MAP_H;
            Tile& t = g.map[y][x];
            if (t.terrain == T_MUD) t.terrain = T_DIRT;
        }
    }
}

void tickWeather() {
    g.statWeather.ticks[g.weather]++;
    tickGround();

    if (weatherWet() || g.weather == W_SNOW || g.weather == W_BLIZZARD) g.dryTicks = 0;
    else g.dryTicks++;

    // The season turned under the current sky: coerce it now, not at the
    // next front (rain doesn't keep falling into midwinter).
    int fit = seasonCoerce(g.weather);
    if (fit != g.weather) {
        g.weather = fit;
        g.weatherTimer = std::min(g.weatherTimer, 300);
        notifyAll(fit == W_SNOW || fit == W_BLIZZARD ? "The rain turns to snow." : "The skies clear.");
    }

    // Dawn fog: one roll per daybreak, only out of a clear sky.
    if (isDawn() && g.tick - g.lastFogRoll > DAY_LENGTH / 2) {
        g.lastFogRoll = g.tick;
        if (g.weather == W_CLEAR) {
            int clim = weatherClimate();
            int chance = (clim == WC_DAMP) ? 45 : (clim == WC_TEMPERATE) ? 25
                       : (clim == WC_COLD) ? 15 : 5;
            Season s = getSeason();
            if (s == AUTUMN) chance += 15; else if (s == SPRING) chance += 10;
            if (g.drought) chance /= 3;
            if (simRand() % 100 < chance) {
                g.weather = W_FOG; g.windStr = 0;
                announceWeather();
            }
        }
    }
    // ...and the sun burns it off by mid-morning.
    if (g.weather == W_FOG && !isDawn() && !isNight() && g.tick - g.lastFogRoll > 200) {
        g.weather = W_CLEAR;
        notifyAll("The mist burns off.");
    }

    if (g.weatherTimer > 0) { g.weatherTimer--; return; }

    // The front arrives; roll the one behind it.
    int prev = g.weather;
    g.weather = seasonCoerce(g.nextWeather);
    g.nextWeather = seasonCoerce(rollFront(g.weather));
    g.weatherTimer = frontDuration(g.weather);
    shiftWind();
    if (g.weather != prev) announceWeather();
}

// ------------------------------------------------------------
// Fire
// ------------------------------------------------------------
bool fireImmune(EntityType t) {
    switch (t) {
        // Stone, earth, water and open fields don't burn.
        case E_WALL: case E_GATE: case E_CASTLE: case E_STONEMASON:
        case E_WELL: case E_SHRINE: case E_RUIN: case E_BRIDGE:
        case E_FARM: case E_WOLF_DEN:
            return true;
        default:
            return !isBuilding(t);
    }
}

void igniteBuilding(Entity& b, int chance100) {
    if (!b.alive || b.burnTicks > 0 || fireImmune(b.type)) return;
    if (b.owner >= MAX_PLAYERS) return;               // neutral sites are stone and ruin
    int c = chance100;
    if (weatherWet())          c /= 4;                // soaked thatch barely catches
    if (g.drought)             c = c * 3 / 2;         // tinder-dry
    if (g.windStr == 2)        c = c * 5 / 4;         // a gale fans every spark
    if (simRand() % 100 >= c) return;
    b.burnTicks = 150 + simRand() % 150;
    g.statWeather.fires++;
    notify(b.owner, std::string("FIRE! Your ") + STATS[b.type].name + " is burning — get peasants to it!");
}

// Wind direction vectors for 0..7 = N,NE,E,SE,S,SW,W,NW (screen y grows down).
static const int kWindDX[8] = { 0, 1, 1, 1, 0,-1,-1,-1 };
static const int kWindDY[8] = {-1,-1, 0, 1, 1, 1, 0,-1 };

static bool candidateForStrike(const Entity& b) {
    return b.alive && b.owner < MAX_PLAYERS && isBuilding(b.type)
        && !fireImmune(b.type) && b.burnTicks == 0;
}

// Lightning in storms, dry-weather sparks in a drought.
static void tickStrikes() {
    bool storm = (g.weather == W_STORM && g.tick % 120 == 0);
    bool tinder = (g.drought && g.tick % 200 == 0);
    if (!storm && !tinder) return;
    std::vector<int> cands;   // indices, in entity order (deterministic)
    for (int i = 0; i < (int)g.entities.size(); i++)
        if (candidateForStrike(g.entities[i])) cands.push_back(i);
    if (cands.empty()) return;
    if (simRand() % (storm ? 3 : 4) != 0) return;
    Entity& b = g.entities[cands[simRand() % cands.size()]];
    igniteBuilding(b, storm ? 100 : 40);
}

void tickFire() {
    tickStrikes();
    if (g.tick % 10 != 0) return;
    int n = (int)g.entities.size();
    for (int i = 0; i < n; i++) {
        Entity& b = g.entities[i];
        if (!b.alive || b.burnTicks <= 0) continue;

        // Bucket line: the owner's peasants beside the blaze beat it down;
        // a well in reach halves the damage (wells already damp siege hits).
        int buckets = 0;
        bool well = false;
        for (auto& u : g.entities) {
            if (!u.alive || u.owner != b.owner) continue;
            if (u.type == E_PEASANT && u.state != S_GARRISONED && distToBuilding(u.x, u.y, b) <= 2) buckets++;
            else if (u.type == E_WELL && !u.underConstruction && dist(u.x, u.y, b.x, b.y) <= 6) well = true;
        }
        int douse = 10 + std::min(buckets, 4) * 15;
        if (weatherWet()) douse += 40;
        b.burnTicks = std::max(0, b.burnTicks - douse);

        int dmg = std::max(1, b.maxHp / 60);
        if (g.drought) dmg = dmg * 3 / 2;
        if (well) dmg = std::max(1, dmg / 2);
        b.hp -= dmg;
        b.alertTicks = 12;
        if (b.hp <= 0) {
            notify(b.owner, std::string("Your ") + STATS[b.type].name + " burned to the ground.");
            g.statWeather.burned++;
            killEntity(b);
            continue;
        }
        if (b.burnTicks == 0) notify(b.owner, std::string("The fire at your ") + STATS[b.type].name + " is out.");

        // Spread every 50 ticks to neighbours within 2 tiles; downwind
        // neighbours are far likelier to catch. Tuned so a breeze rarely
        // jumps a gap, but a gale in a drought can take a packed street.
        if (b.burnTicks > 0 && g.tick % 50 == 0) {
            auto& bs = STATS[b.type];
            int bcx = b.x + bs.sizeW / 2, bcy = b.y + bs.sizeH / 2;
            for (int j = 0; j < n; j++) {
                if (j == i) continue;
                Entity& o = g.entities[j];
                if (!candidateForStrike(o)) continue;
                if (distToBuilding(bcx, bcy, o) > 2 + bs.sizeW / 2) continue;
                int chance = 2;
                if (g.windStr > 0) {
                    int dx = o.x - bcx, dy = o.y - bcy;
                    if (dx * kWindDX[g.windDir] + dy * kWindDY[g.windDir] > 0) chance += 4 * g.windStr;
                }
                igniteBuilding(o, chance);
            }
        }
    }
}

// ------------------------------------------------------------
// Seasonal water: spring floods, summer droughts.
// Tile.seasonal: 1 = flooded (was land), 2 = dried (was water).
// g.flooded: 0 = not yet rolled this spring, 1 = up, 2 = spent.
// ------------------------------------------------------------
static bool isOpenLand(Terrain t) {
    return t == T_GRASS || t == T_TALL_GRASS || t == T_FLOWERS
        || t == T_MEADOW || t == T_DIRT || t == T_MUD;
}

static bool nearTerrain(int x, int y, int r, Terrain a, Terrain b) {
    for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) {
        int nx = x + dx, ny = y + dy;
        if (!inBounds(nx, ny)) continue;
        Terrain t = g.map[ny][nx].terrain;
        if (t == a || t == b) return true;
    }
    return false;
}

static void raiseFlood() {
    int reach = (weatherClimate() == WC_DAMP) ? 2 : 1;
    std::vector<std::pair<int,int>> cand;
    for (int y = 0; y < MAP_H; y++) for (int x = 0; x < MAP_W; x++) {
        Tile& t = g.map[y][x];
        if (t.seasonal || t.elev != 0 || !isOpenLand(t.terrain)) continue;
        if (!nearTerrain(x, y, reach, T_WATER, T_SHALLOWS)) continue;
        cand.push_back({x, y});
    }
    for (auto& c : cand) {
        if (simRand() % 100 >= 65) continue;            // patchy water-meadows, not a lake
        if (entityAt(c.first, c.second)) continue;      // never drown a unit or footing
        Tile& t = g.map[c.second][c.first];
        t.seasonOrig = t.terrain;
        t.terrain = T_MARSH;
        t.seasonal = 1;
    }
}

static void lowerRivers() {
    // Pass 1 marks, pass 2 applies — so the drying doesn't feed on itself.
    std::vector<std::pair<int,int>> dry, ford;
    for (int y = 0; y < MAP_H; y++) for (int x = 0; x < MAP_W; x++) {
        Tile& t = g.map[y][x];
        if (t.seasonal) continue;
        if (t.terrain == T_SHALLOWS) {
            bool land = false;
            for (int dy = -1; dy <= 1 && !land; dy++) for (int dx = -1; dx <= 1 && !land; dx++) {
                int nx = x + dx, ny = y + dy;
                if (!inBounds(nx, ny)) continue;
                Terrain n = g.map[ny][nx].terrain;
                land = (n != T_WATER && n != T_SHALLOWS && n != T_FISH && n != T_REEDS);
            }
            if (land) dry.push_back({x, y});
        } else if (t.terrain == T_WATER && nearTerrain(x, y, 1, T_SHALLOWS, T_SHALLOWS)
                   && nearTerrain(x, y, 2, T_GRASS, T_DIRT)) {
            ford.push_back({x, y});   // narrow channels drop to wading depth
        }
    }
    for (auto& c : dry) {
        if (simRand() % 100 >= 70 || entityAt(c.first, c.second)) continue;
        Tile& t = g.map[c.second][c.first];
        t.seasonOrig = t.terrain; t.terrain = T_DIRT; t.seasonal = 2;
    }
    for (auto& c : ford) {
        if (simRand() % 100 >= 50 || entityAt(c.first, c.second)) continue;
        Tile& t = g.map[c.second][c.first];
        t.seasonOrig = t.terrain; t.terrain = T_SHALLOWS; t.seasonal = 2;
    }
}

// Put seasonal tiles of `kind` back — except where something stands on
// them (a unit on a returning river would be stranded); those retry later.
static int restoreSeasonal(int kind) {
    int left = 0;
    for (int y = 0; y < MAP_H; y++) for (int x = 0; x < MAP_W; x++) {
        Tile& t = g.map[y][x];
        if (t.seasonal != kind) continue;
        if (entityAt(x, y)) { left++; continue; }
        // Only undo our own change; if something else re-terrained the tile
        // meanwhile (mud, paving), the season's mark just lapses.
        Terrain ours = (kind == 1) ? T_MARSH : (t.seasonOrig == T_WATER ? T_SHALLOWS : T_DIRT);
        if (t.terrain == ours) t.terrain = t.seasonOrig;
        t.seasonal = 0;
    }
    return left;
}

void tickSeasonalWater() {
    if (g.tick % 50 != 0) return;
    Season s = getSeason();
    float sp = getSeasonProgress();
    // weatherClimate() scans the map — only ask when a roll needs it.

    // Spring flood: once the thaw has run (~45% into spring), the melt
    // comes down the rivers. Dry lands rarely flood.
    if (s == SPRING && g.flooded == 0 && sp >= 0.45f) {
        int clim = weatherClimate();
        int chance = (clim == WC_DAMP) ? 70 : (clim == WC_TEMPERATE) ? 45
                   : (clim == WC_COLD) ? 30 : 10;
        if (simRand() % 100 < chance) {
            raiseFlood();
            g.statWeather.floods++;
            g.flooded = 1;
            notifyAll("The spring melt floods the riverbanks — the water-meadows are marsh until summer.");
        } else {
            g.flooded = 2;
        }
    }
    if (g.flooded == 1 && (s != SPRING || sp >= 0.85f)) {
        g.flooded = 2;
        notifyAll("The floodwaters recede.");
    }
    if (s == SUMMER) g.flooded = 0;   // re-arm for next spring

    // Summer drought: a long dry spell lowers the rivers (new fords) and
    // parches the fields. Rain, or the turn of the season, breaks it.
    int clim = (s == SUMMER && !g.drought && g.dryTicks >= 1200 && g.tick % 500 == 0)
             ? weatherClimate() : WC_DAMP;   // one drought roll per ~40s dry spell
    if (clim != WC_DAMP) {
        int chance = (clim == WC_ARID) ? 50 : (clim == WC_TEMPERATE) ? 25 : 15;
        if (simRand() % 100 < chance) {
            g.drought = 1;
            lowerRivers();
            g.statWeather.droughts++;
            notifyAll("DROUGHT. The rivers run low — fords open, fields thirst, thatch is tinder.");
        }
    }
    if (g.drought && (weatherWet() || s != SUMMER)) {
        g.drought = 0;
        notifyAll("The drought breaks.");
    }

    if (g.flooded != 1) restoreSeasonal(1);
    if (!g.drought)     restoreSeasonal(2);
}

// ------------------------------------------------------------
// Winter hearths
// ------------------------------------------------------------
// Wood burned per winter hunger cycle (100 ticks) to keep the hearths lit.
int firewoodNeed(int player) {
    int need = 0;
    for (auto& e : g.entities) {
        if (!e.alive || e.owner != player || e.underConstruction) continue;
        switch (e.type) {
            case E_HOUSE: case E_TAVERN:                  need += 1; break;
            case E_TOWNHALL: case E_CASTLE: case E_MANOR: need += 2; break;
            default: break;
        }
    }
    if (g.winterSeverity == 2) need += need / 2;
    return need;
}

// ------------------------------------------------------------
// Glaciers (Switzerland map): permanent ice is a shortcut over the Alps,
// but it bites. Every 50 ticks each unit standing on it loses 1 HP — 2 in
// winter or a blizzard — unless ale-warmed. Garrisoned units are inside.
// ------------------------------------------------------------
void tickGlaciers() {
    if (g.tick % 50 != 0) return;
    int bite = (getSeason() == WINTER || g.weather == W_BLIZZARD) ? 2 : 1;
    bool warned[MAX_PLAYERS] = {};
    for (auto& e : g.entities) {
        if (!e.alive || !isUnit(e.type) || e.state == S_GARRISONED || isNaval(e.type)) continue;
        if (e.owner >= MAX_PLAYERS) continue;               // wildlife knows the mountain
        if (g.map[e.y][e.x].terrain != T_GLACIER || e.aleTicks > 0) continue;
        e.hp -= bite;
        if (e.hp <= 0) { killEntity(e); continue; }
        if (!warned[e.owner]) {
            warned[e.owner] = true;
            notifyThrottled(e.owner, "Your men are freezing on the glacier - cross quickly, or warm them with ale.", 300);
        }
    }
}
