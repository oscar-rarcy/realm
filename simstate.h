// simstate.h — THE list of simulation state. Save, load and the desync hash
// all walk these visitors, so a field added here is saved, loaded and hashed
// at once; a field missing here is missing from all three (and --test-save
// catches it). Add new sim state HERE, append-only, then bump SAVE_VERSION.
//
// A visitor V provides:
//   v(field)          — any trivially-copyable scalar or fixed array
//   v.local(field)    — saved, but NOT hashed: legitimately differs between
//                       machines in one MP match (local-seat UI throttles,
//                       cosmetics) or is a pure derivation recomputed anyway
//   v.vec(vector)     — std::vector of trivially-copyable elements
// Include only from save.cpp and commands.cpp.
#pragma once
#include "realm.h"

template<class V> void visitTile(V& v, Tile& t) {
    v(t.terrain); v(t.resources); v(t.biome);
    v.local(t.visible); v.local(t.explored);   // fog: rebuilt by updateFog
    v(t.preWinterTerrain); v(t.wear); v(t.elev);
    v(t.lootGold); v(t.lootWood); v(t.lootFood);
    v(t.seasonal); v(t.seasonOrig);
}

template<class V> void visitPlayer(V& v, Player& p) {
    v(p.gold); v(p.wood); v(p.food); v(p.supply); v(p.supplyMax);
    v(p.alive); v(p.research); v(p.aiWaveCd); v(p.era); v(p.civ);
    v(p.aiPersona); v(p.aiRaidCd); v(p.hearthsCold);
}

template<class V> void visitEntity(V& v, Entity& e) {
    v(e.id); v(e.type); v(e.owner);
    v(e.x); v(e.y); v(e.hp); v(e.maxHp);
    v(e.state); v(e.targetId); v(e.targetX); v(e.targetY);
    v.vec(e.path); v(e.pathIdx);
    v(e.moveCd); v(e.atkCd); v(e.gatherCd); v(e.gatherType);
    v(e.producing); v(e.prodProgress); v(e.prodTime);
    v(e.underConstruction); v(e.alive);
    v(e.rallyX); v(e.rallyY);
    v(e.carrying); v(e.stuckTicks); v(e.alertTicks);
    v(e.rallySet); v(e.researching);
    v(e.attackMove); v(e.holdPosition);
    v(e.gateOpen); v(e.gateLocked);
    v(e.convertTicks); v(e.retreating);
    v(e.packed); v(e.packTicks);
    v.vec(e.queue); v.vec(e.garrison); v.vec(e.waypoints);
    v(e.patrolMode);
    v(e.storeGold); v(e.storeWood); v(e.storeFood);
    v(e.foodKind); v(e.aleTicks);
    v(e.morale); v(e.routTicks); v(e.chargeSteps);
    v(e.stamina); v(e.kills);
    v(e.prisoner); v(e.origOwner); v(e.captureTicks);
    v(e.entrenchTicks); v(e.burnTicks);
}

// Game scalars. peekSave() reads the first five directly — keep them first.
template<class V> void visitGameScalars(V& v) {
    v(g.nextId); v(g.tick);
    v(g.dayPhase); v(g.seasonPhase);
    v(g.year);
    v(g.prevSeason); v(g.prevTimePhase);
    v.local(g.attackNotifyCd);   // throttles the LOCAL seat's "under attack" line
    v(g.weather); v(g.weatherTimer);
    v(g.biomeChoice); v(g.layoutChoice);
    v(g.simSeed);
    v.local(g.playerColor);      // this machine's colour pick
    v(g.winner); v(g.aiTimer); v(g.farmTimer);
    v(g.rngState);
    v(g.difficulty); v(g.winterSeverity);
    v(g.siteHoldOwner); v(g.siteHoldTicks);
    v(g.nextWeather); v(g.windDir); v(g.windStr);
    v(g.dryTicks); v(g.drought); v(g.flooded); v(g.lastFogRoll);
}

// The whole sim in file order: scalars, players, map, entities.
// `skipDead` (hash only): dead entities linger in the vector until compaction
// at a point that's deterministic but not worth pinning — hash the living.
template<class V> void visitSim(V& v, bool skipDead) {
    visitGameScalars(v);
    for (auto& p : g.players) visitPlayer(v, p);
    for (int y = 0; y < MAP_H; y++) for (int x = 0; x < MAP_W; x++) visitTile(v, g.map[y][x]);
    v.entityCount(g.entities);
    for (auto& e : g.entities) {
        if (skipDead && !e.alive) continue;
        visitEntity(v, e);
    }
}
