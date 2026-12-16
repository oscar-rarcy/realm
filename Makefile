CXX ?= g++
# -ffp-contract=off: never fuse a*b+c into FMA (arm64 clang does by default),
# so float sim math rounds identically on every platform (lockstep MP).
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8 -ffp-contract=off
PKG_CONFIG ?= pkg-config

TARGET := realm
# Object basenames, shared by both backends. Terminal objects build into
# obj/, the SDL-shim objects into gui/ — so the repo root stays clean.
OBJ_NAMES := main.o menu.o globals.o mapgen.o entity.o pathfind.o combat.o world.o ai.o render.o ui.o input.o display.o save.o commands.o net.o weather.o
OBJS := $(addprefix obj/,$(OBJ_NAMES))

# Use wide ncurses for UTF-8/Unicode glyph output. Falls back to -lncursesw
# if pkg-config is unavailable.
NCURSES_CFLAGS := $(shell $(PKG_CONFIG) --cflags ncursesw 2>/dev/null)
NCURSES_LIBS   := $(shell $(PKG_CONFIG) --libs ncursesw 2>/dev/null || echo -lncursesw)

# Platform link extras: Winsock on Windows (MSYS2/MinGW); nothing elsewhere.
# macOS and Linux need no additions — BSD sockets live in libc.
ifeq ($(OS),Windows_NT)
PLATFORM_LIBS := -lws2_32
else
PLATFORM_LIBS :=
endif

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJS) $(NCURSES_LIBS) $(PLATFORM_LIBS)

obj/%.o: %.cpp realm.h simstate.h | obj
	$(CXX) $(CXXFLAGS) $(NCURSES_CFLAGS) -c -o $@ $<

obj:
	mkdir -p obj

# --- Standalone GUI build: same sources, SDL shim backend ---
GUI_TARGET := realm-gui
GUI_OBJS   := $(addprefix gui/,$(OBJ_NAMES)) gui/sdl_shim.o
SDL_CFLAGS := $(shell $(PKG_CONFIG) --cflags sdl2 SDL2_ttf SDL2_mixer 2>/dev/null)
SDL_LIBS   := $(shell $(PKG_CONFIG) --libs sdl2 SDL2_ttf SDL2_mixer 2>/dev/null)
# Late-2026 Homebrew/MSYS2 replaced SDL2 with sdl2-compat (SDL2's API over
# SDL3), which ships sdl2-compat.pc but no sdl2.pc — so the query above fails
# because SDL2_ttf.pc/SDL2_mixer.pc still "Require: sdl2". sdl2-config is
# still shipped and the ttf/mixer headers sit beside SDL.h, so fall back.
ifeq ($(strip $(SDL_LIBS)),)
SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null)
SDL_LIBS   := $(shell sdl2-config --libs 2>/dev/null) -lSDL2_ttf -lSDL2_mixer
endif
ifeq ($(OS),Windows_NT)
# We define main() ourselves (SDL_MAIN_HANDLED in sdl_shim.cpp). MSYS2's
# sdl2.pc plays the whole SDL_main game: -Dmain=SDL_main in Cflags renames
# every main it can see, and -lSDL2main provides the WinMain that would call
# it. Strip both sides, keep the console subsystem so --verify/--net-*
# output stays visible.
SDL_CFLAGS := $(filter-out -Dmain=SDL_main,$(SDL_CFLAGS))
SDL_LIBS   := $(filter-out -lSDL2main -mwindows,$(SDL_LIBS))
endif

gui-build: $(GUI_TARGET)

$(GUI_TARGET): $(GUI_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(GUI_OBJS) $(SDL_LIBS) $(PLATFORM_LIBS)

gui/%.o: %.cpp realm.h simstate.h sdl_shim.h | gui
	$(CXX) $(CXXFLAGS) -DUSE_SDL_SHIM $(SDL_CFLAGS) -c -o $@ $<

gui:
	mkdir -p gui

# Self-contained Realm.app (Apple Silicon) — bundles the SDL dylibs so the app
# runs on a Mac without Homebrew. See make-app.sh.
app:
	./make-app.sh

# --- Browser build: same sources + SDL shim, compiled to WebAssembly ---
# Emscripten's SDL2/SDL2_ttf ports supply the platform; ASYNCIFY lets the
# game's ordinary blocking loops (menus, the match loop) yield to the
# browser event loop; IDBFS persists saves/replays/config across reloads.
# JetBrains Mono (OFL) is preloaded at /fonts — no system fonts in a tab.
# Output: web/index.html (+ .js/.wasm/.data). Serve the web/ directory over
# HTTP (python3 -m http.server -d web) — file:// can't fetch wasm.
EMXX ?= em++
WEB_SRCS := $(OBJ_NAMES:.o=.cpp) sdl_shim.cpp
# RELAY_URL bakes a default multiplayer relay into the build so friends don't
# have to type it (they can still override it in the lobby). Leave unset to use
# the ws://localhost:7523 default from realm.h.
WEB_RELAY_DEF := $(if $(RELAY_URL),-DREALM_RELAY_URL='"$(RELAY_URL)"')
web: web/fonts/JetBrainsMono-Regular.ttf web/shell.html
	$(EMXX) -std=c++17 -O2 -ffp-contract=off -DUSE_SDL_SHIM $(WEB_RELAY_DEF) \
	  -finput-charset=UTF-8 -fexec-charset=UTF-8 \
	  -sUSE_SDL=2 -sUSE_SDL_TTF=2 \
	  -sASYNCIFY -sALLOW_MEMORY_GROWTH=0 -sINITIAL_MEMORY=256MB \
	  -sEXIT_RUNTIME=0 -lidbfs.js -lwebsocket.js \
	  --preload-file web/fonts@/fonts \
	  --shell-file web/shell.html \
	  -o web/index.html $(WEB_SRCS)
	@echo "==> web/index.html ready. Try: python3 -m http.server 8080 -d web"

# The post-change gate: determinism double-run + the raid pipeline. Run this
# after ANY edit — if it passes, the sim still reproduces and replays/
# multiplayer still stand. (CI runs the same on every push, on 3 OSes.)
check: all
	./realm --verify 12345 3000 2 | head -1 > /tmp/realm-check-a.txt
	./realm --verify 12345 3000 2 | head -1 > /tmp/realm-check-b.txt
	@[ "$$(cat /tmp/realm-check-a.txt)" = "$$(cat /tmp/realm-check-b.txt)" ] \
	  && echo "OK determinism: $$(cat /tmp/realm-check-a.txt)" \
	  || (echo "FAIL: two runs of the same seed differ!"; exit 1)
	./realm --test-raid
	./realm --test-sow
	./realm --test-save
	./realm --test-glacier
	@echo "OK all checks passed."

# Friend-ready zip on the Desktop: Realm/ = Realm.app + the Gatekeeper /
# multiplayer READ ME (share/READ ME FIRST.txt is the source of truth).
share: app
	rm -rf /tmp/RealmShare && mkdir -p /tmp/RealmShare/Realm
	ditto Realm.app /tmp/RealmShare/Realm/Realm.app
	cp "share/READ ME FIRST.txt" "/tmp/RealmShare/Realm/READ ME FIRST.txt"
	ditto -c -k --keepParent /tmp/RealmShare/Realm ~/Desktop/Realm-mac.zip
	@echo "==> ~/Desktop/Realm-mac.zip refreshed."

clean:
	rm -f $(OBJS) $(TARGET) $(GUI_OBJS) $(GUI_TARGET)
	rm -rf obj gui Realm.app Realm.zip
	rm -f web/index.html web/index.js web/index.wasm web/index.data

.PHONY: all clean gui-build app share check web
