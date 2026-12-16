# Build switzerland_map.h — the "Switzerland" layout — from real geography.
#
#   python3 tools/switzerland/fetch_dem.py <cache> <dem.json>      (elevation)
#   python3 tools/switzerland/build_map.py <dem.json> <natural-earth dir> \
#           switzerland_map.h [preview.png]
#
# Sources:
#   Border, lakes, rivers, glaciers: Natural Earth 1:10m (public domain),
#     github.com/nvkelso/natural-earth-vector  (geojson/ne_10m_*.geojson)
#   Elevation: AWS Terrain Tiles (Mapzen terrarium, zoom 10): SRTM,
#     EU-DEM and other open sources — see github.com/tilezen/joerd.
# Projection: grid.py (2.12 km per tile, Switzerland centred in 180x110).
#
# The output is plain data — tile classes, the border mask and a landmark
# table — so the game never needs the network or these tools to build.
import heapq, json, math, os, random, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from grid import MAP_W, MAP_H, lonlat_to_tile, tile_to_lonlat

dem_path, ne_dir, out_h = sys.argv[1], sys.argv[2], sys.argv[3]
preview = sys.argv[4] if len(sys.argv) > 4 else None
DEM = json.load(open(dem_path))            # [y][x] = [min, mean, max] metres
rng = random.Random(1291)                  # 1291: the Federal Charter

# ---------------------------------------------------------------- geometry
def load(name):
    return json.load(open(f'{ne_dir}/{name}.geojson'))['features']

def polys_of(geom):
    if geom['type'] == 'Polygon': return [geom['coordinates']]
    if geom['type'] == 'MultiPolygon': return geom['coordinates']
    return []

def lines_of(geom):
    if geom['type'] == 'LineString': return [geom['coordinates']]
    if geom['type'] == 'MultiLineString': return geom['coordinates']
    return []

def to_tile_ring(ring): return [lonlat_to_tile(lon, lat) for lon, lat in ring]

def inside(px, py, rings):
    """Even-odd test against a polygon's rings (outer + holes), tile coords."""
    c = False
    for ring in rings:
        n = len(ring)
        for i in range(n):
            x1, y1 = ring[i]; x2, y2 = ring[(i + 1) % n]
            if (y1 > py) != (y2 > py) and px < (x2 - x1) * (py - y1) / (y2 - y1) + x1:
                c = not c
    return c

def raster_polys(features, sub=3, need=4, filt=None):
    """Tiles where >= need of sub*sub samples fall inside any polygon."""
    hit = [[0] * MAP_W for _ in range(MAP_H)]
    for f in features:
        if filt and not filt(f): continue
        for poly in polys_of(f['geometry']):
            rings = [to_tile_ring(r) for r in poly]
            xs = [p[0] for p in rings[0]]; ys = [p[1] for p in rings[0]]
            x0, x1 = max(0, int(min(xs))), min(MAP_W - 1, int(max(xs)))
            y0, y1 = max(0, int(min(ys))), min(MAP_H - 1, int(max(ys)))
            for y in range(y0, y1 + 1):
                for x in range(x0, x1 + 1):
                    k = sum(inside(x + (sx + 0.5) / sub, y + (sy + 0.5) / sub, rings)
                            for sy in range(sub) for sx in range(sub))
                    hit[y][x] = max(hit[y][x], k)
    return [[hit[y][x] >= need for x in range(MAP_W)] for y in range(MAP_H)]

def raster_line(pts):
    out = []
    for (ax, ay), (bx, by) in zip(pts, pts[1:]):
        steps = max(1, int(max(abs(bx - ax), abs(by - ay)) * 3))
        for i in range(steps + 1):
            t = i / steps
            x, y = int(ax + (bx - ax) * t), int(ay + (by - ay) * t)
            if 0 <= x < MAP_W and 0 <= y < MAP_H and (not out or out[-1] != (x, y)):
                out.append((x, y))
    return out

# ------------------------------------------------------------ data layers
che = next(f for f in load('ne_10m_admin_0_countries') if f['properties'].get('ADM0_A3') == 'CHE')
swiss = raster_polys([che], sub=1, need=1)                 # tile centre inside the border
lakes = raster_polys(load('ne_10m_lakes') + load('ne_10m_lakes_europe'), sub=3, need=4)
glacier = raster_polys(load('ne_10m_glaciated_areas'), sub=3, need=4)

DEEP = {'Rhein', 'Rhin', 'Rhine', 'Rhône', 'Rhne', 'Aare'}
river = [[0] * MAP_W for _ in range(MAP_H)]          # 0 none, 1 shallow, 2 deep
river_paths = []
for f in load('ne_10m_rivers_lake_centerlines') + load('ne_10m_rivers_europe'):
    name = f['properties'].get('name') or ''
    for line in lines_of(f['geometry']):
        cells = raster_line([lonlat_to_tile(lon, lat) for lon, lat in line])
        if not cells: continue
        deep = name in DEEP
        river_paths.append((name, deep, cells))
        for x, y in cells:
            if not lakes[y][x]: river[y][x] = max(river[y][x], 2 if deep else 1)

# ------------------------------------------------------------ smooth noise
def value_noise(scale, seed):
    r = random.Random(seed)
    gw, gh = MAP_W // scale + 2, MAP_H // scale + 2
    lat = [[r.random() for _ in range(gw)] for _ in range(gh)]
    def f(x, y):
        fx, fy = x / scale, y / scale; ix, iy = int(fx), int(fy); tx, ty = fx - ix, fy - iy
        a = lat[iy][ix] + (lat[iy][ix + 1] - lat[iy][ix]) * tx
        b = lat[iy + 1][ix] + (lat[iy + 1][ix + 1] - lat[iy + 1][ix]) * tx
        return a + (b - a) * ty
    return f
n_forest = value_noise(5, 11); n_fine = value_noise(2, 12); n_farm = value_noise(7, 13)

# ------------------------------------------------------------ terrain
# Classes (one char each; mapgen.cpp maps them to Terrain):
#   ~ deep water   - shallows/ford   = bridge   # road     . grass
#   , meadow       " alpine pasture  * flowers  % wheat    T oak/beech
#   Y pine/larch   : scree/gravel    o snowfield G glacier ^ peak (impassable)
#   n hills        | reeds           $ gold     b berries
T = [['.'] * MAP_W for _ in range(MAP_H)]
zone = [[0] * MAP_W for _ in range(MAP_H)]       # 0 <900m 1 <1500 2 <2000 3 <2600 4 higher
for y in range(MAP_H):
    for x in range(MAP_W):
        lo, mean, hi = DEM[y][x]
        z = 0 if mean < 900 else 1 if mean < 1500 else 2 if mean < 2000 else 3 if mean < 2600 else 4
        zone[y][x] = z
        nf, nn = n_forest(x, y), n_fine(x, y)
        relief = hi - lo
        if lakes[y][x]:
            T[y][x] = '~'; continue
        if z == 0:
            if nf > 0.64:                     c = 'T' if nn > 0.25 else 'Y'
            elif n_farm(x, y) > 0.62 and swiss[y][x] and nn > 0.3: c = '%'
            elif nn > 0.85:                   c = '*'
            elif nn > 0.62:                   c = ','
            else:                             c = '.'
        elif z == 1:
            if relief > 1100 and lo > 900:    c = 'n'
            elif nf > 0.46:                   c = 'T' if mean < 1200 and nn > 0.4 else 'Y'
            elif nn > 0.55:                   c = ','
            else:                             c = '.'
        elif z == 2:
            if nf > 0.42:                     c = 'Y'
            elif nn > 0.5:                    c = '"'
            else:                             c = ','
        elif z == 3:
            if glacier[y][x] and mean > 2300: c = 'G'
            elif relief >= 900 and lo >= 1600: c = '^'    # steep high ridge, no way through
            elif nn > 0.55:                   c = ':'
            elif nn > 0.18:                   c = '"'
            else:                             c = 'o'
        else:
            if hi >= 3900 and mean >= 3300:   c = '^'     # summits stand out of the ice
            elif glacier[y][x]:               c = 'G'
            elif lo >= 2300:                  c = '^'     # rock wall: no saddle inside the tile
            elif nn > 0.5:                    c = 'o'     # a saddle: snow or scree, walkable
            else:                             c = ':'
        T[y][x] = c
        if river[y][x] == 2: T[y][x] = '~'
        elif river[y][x] == 1 and z <= 2: T[y][x] = '-'

# Reed beds where lowland meets lake water (Grande Cariçaie, the Linth plain,
# the Rhine delta at the Bodensee).
for y in range(1, MAP_H - 1):
    for x in range(1, MAP_W - 1):
        if T[y][x] in '.,*' and zone[y][x] == 0 and n_fine(MAP_W - 1 - x, y) > 0.72:
            if any(lakes[y + dy][x + dx] for dy in (-1, 0, 1) for dx in (-1, 0, 1)):
                T[y][x] = '|'

# Fords on the deep rivers: every ~9 tiles along the course.
for name, deep, cells in river_paths:
    if not deep: continue
    for i, (x, y) in enumerate(cells):
        if i % 9 == 4 and T[y][x] == '~' and not lakes[y][x]: T[y][x] = '-'

# ------------------------------------------------------------ landmarks
def tl(lon, lat):
    x, y = lonlat_to_tile(lon, lat); return int(x), int(y)

# Spawn order: the first N cities seat N players (spread for every count).
CITIES = [('Geneva', 6.143, 46.204), ('Zurich', 8.540, 47.377), ('Lugano', 8.951, 46.004),
          ('Basel', 7.588, 47.559), ('Chur', 9.532, 46.850), ('Bern', 7.447, 46.948),
          ('Lausanne', 6.633, 46.520), ('St. Gallen', 9.377, 47.424)]
SITES = [  # kind, name, lon, lat
    ('SHRINE', 'Great St Bernard Hospice', 7.171, 45.869),
    ('SHRINE', 'Gotthard Hospice', 8.564, 46.559),
    ('SHRINE', 'Simplon Hospice', 8.031, 46.248),
    ('SHRINE', 'Einsiedeln Abbey', 8.752, 47.127),
    ('RUIN', 'Chillon', 6.927, 46.414),
    ('RUIN', 'Castelgrande', 9.022, 46.193),
    ('RUIN', 'Habsburg', 8.182, 47.462),
    ('WATERMILL', 'Rhine Falls', 8.615, 47.678),
    ('WATERMILL', 'Lucerne', 8.307, 47.052),
    ('TRADING_POST', 'Olten', 7.903, 47.350),
    ('TRADING_POST', 'Martigny', 7.072, 46.102),
    ('MONOLITH', 'Ruetli', 8.593, 46.968),
    # Historic mines and placer gold (salt and silver count as treasure too).
    ('GOLD', 'Napf river gold', 7.940, 47.005),
    ('GOLD', 'Gondo gold mine', 8.140, 46.196),
    ('GOLD', 'Calanda gold mine', 9.470, 46.880),
    ('GOLD', 'Astano gold mine', 8.810, 46.010),
    ('GOLD', 'Gonzen iron mine', 9.430, 47.050),
    ('GOLD', 'Delemont iron ore', 7.340, 47.360),
    ('GOLD', 'Bex salt mines', 7.010, 46.250),
    ('GOLD', 'Schweizerhalle salt', 7.680, 47.530),
    ('GOLD', 'S-charl silver mine', 10.330, 46.730),
    ('GOLD', 'Trachsellauenen silver', 7.880, 46.530),
    ('GOLD', 'Goppenstein lead mine', 7.750, 46.370),
    ('GOLD', 'Anniviers copper', 7.600, 46.230),
]

# ------------------------------------------------------------ roads (A*)
COST = {'~': 60, '-': 8, '^': 40, 'G': 14, 'o': 9, ':': 6, '"': 4, 'Y': 3, 'T': 3,
        'n': 4, '|': 6, '%': 1.5, '.': 1, ',': 1, '*': 1}
def road_cost(x, y):
    c = COST.get(T[y][x], 2)
    if lakes[y][x]: c = 400                       # never run a road over a lake
    return c + DEM[y][x][1] / 1500                # prefer the valley floor

def astar(a, b):
    dist = {a: 0}; prev = {}; pq = [(0, 0, a)]       # (priority, cost so far, tile)
    while pq:
        _, d, cur = heapq.heappop(pq)
        if cur == b: break
        if d > dist[cur]: continue
        x, y = cur
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)):
            nx, ny = x + dx, y + dy
            if not (0 <= nx < MAP_W and 0 <= ny < MAP_H): continue
            nd = d + road_cost(nx, ny) * (1.4 if dx and dy else 1)
            if nd < dist.get((nx, ny), 1e18):
                dist[(nx, ny)] = nd; prev[(nx, ny)] = cur
                heapq.heappush(pq, (nd + 0.8 * math.hypot(b[0] - nx, b[1] - ny), nd, (nx, ny)))
    path = [b]
    while path[-1] != a: path.append(prev[path[-1]])
    return path[::-1]

ROUTES = [
    [(6.143, 46.204), (6.239, 46.383), (6.633, 46.520), (7.161, 46.806), (7.447, 46.948),
     (7.903, 47.350), (8.044, 47.392), (8.306, 47.473), (8.540, 47.377), (8.724, 47.500), (9.377, 47.424)],
    [(7.588, 47.559), (7.734, 47.484), (7.903, 47.350), (8.309, 47.050), (8.654, 47.021), (8.644, 46.880),
     (8.594, 46.636), (8.562, 46.559), (8.610, 46.529), (9.023, 46.195), (8.951, 46.004)],          # Gotthard
    [(6.633, 46.520), (6.843, 46.462), (7.072, 46.102), (7.359, 46.233), (7.882, 46.294),
     (7.988, 46.316), (8.031, 46.251), (8.140, 46.196), (8.292, 46.115)],                         # Simplon
    [(7.072, 46.102), (7.171, 45.869)],                                                           # Gr. St Bernard
    [(8.540, 47.377), (8.817, 47.226), (9.312, 47.124), (9.443, 47.048), (9.532, 46.850),
     (9.578, 46.660), (9.730, 46.471), (9.838, 46.498)],                                          # Julier
    [(7.447, 46.948), (7.628, 46.758), (7.864, 46.686), (8.187, 46.727), (8.333, 46.561),
     (8.360, 46.564), (8.415, 46.573), (8.594, 46.636)],                                          # Grimsel-Furka
    [(7.588, 47.559), (7.344, 47.366), (7.247, 47.137), (6.931, 46.990), (6.641, 46.778), (6.633, 46.520)],
    [(9.377, 47.424), (9.547, 47.377), (9.476, 47.167), (9.443, 47.048)],                         # Rhine valley
    [(9.532, 46.850), (8.853, 46.703), (8.671, 46.659), (8.594, 46.636)],                         # Oberalp
    [(9.023, 46.195), (9.190, 46.463), (9.440, 46.698), (9.532, 46.850)],                         # San Bernardino
    [(9.838, 46.498), (10.093, 46.700), (10.301, 46.797)],                                        # Engadin
    [(7.588, 47.559), (8.044, 47.392)],                                                           # Basel-Aarau
]
road = [[False] * MAP_W for _ in range(MAP_H)]
for route in ROUTES:
    pts = [tl(*p) for p in route]
    for a, b in zip(pts, pts[1:]):
        for x, y in astar(a, b): road[y][x] = True
for y in range(MAP_H):
    for x in range(MAP_W):
        if not road[y][x]: continue
        if T[y][x] in '~-': T[y][x] = '='          # river crossings get a bridge
        else: T[y][x] = '#'                       # (the A* keeps roads off lakes)

# Gold deposits at the historic mines (runtime tops up resources).
for kind, name, lon, lat in SITES:
    if kind != 'GOLD': continue
    cx, cy = tl(lon, lat); placed = 0
    for r in range(0, 4):
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                x, y = cx + dx, cy + dy
                if placed < 4 and 0 <= x < MAP_W and 0 <= y < MAP_H and T[y][x] in '.,*"Y:Tno%' :
                    T[y][x] = '$'; placed += 1

# ------------------------------------------------------------ checks
PASS = set('-=#.,"*%TY:oGn|$b')
def reach(start):
    seen = {start}; st = [start]
    while st:
        x, y = st.pop()
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = x + dx, y + dy
            if 0 <= nx < MAP_W and 0 <= ny < MAP_H and (nx, ny) not in seen and T[ny][nx] in PASS:
                seen.add((nx, ny)); st.append((nx, ny))
    return seen

def nearest_pass(x, y):
    for r in range(8):
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                if 0 <= x + dx < MAP_W and 0 <= y + dy < MAP_H and T[y + dy][x + dx] in PASS:
                    return x + dx, y + dy
    return x, y

home = reach(nearest_pass(*tl(*CITIES[0][1:])))
for name, lon, lat in CITIES:
    print(f'{name:12} tile {tl(lon, lat)} reachable from Geneva: {nearest_pass(*tl(lon, lat)) in home}')
counts = {}
for y in range(MAP_H):
    for x in range(MAP_W):
        if swiss[y][x]: counts[T[y][x]] = counts.get(T[y][x], 0) + 1
tot = sum(counts.values())
print('inside Switzerland:', tot, 'tiles;', ', '.join(f"{k}:{100 * v // tot}%" for k, v in sorted(counts.items(), key=lambda kv: -kv[1])))

# ------------------------------------------------------------ emit
with open(out_h, 'w') as f:
    f.write('// GENERATED by tools/switzerland/build_map.py — do not edit by hand.\n')
    f.write('// Switzerland at 2.12 km per tile. Border, lakes, rivers and glaciers:\n')
    f.write('// Natural Earth 1:10m (public domain). Elevation: AWS Terrain Tiles\n')
    f.write('// (Mapzen terrarium; SRTM, EU-DEM and other open sources).\n')
    f.write('#pragma once\n\n')
    f.write('// Tile classes (see build_map.py for the legend).\n')
    f.write(f'static const char* const SWISS_TERRAIN[{MAP_H}] = {{\n')
    for y in range(MAP_H):
        row = ''.join(T[y]).replace('\\', '\\\\').replace('"', '\\"')
        f.write(f'    "{row}",\n')
    f.write('};\n\n// Elevation zone: 0 <900 m, 1 <1500, 2 <2000, 3 <2600, 4 above.\n')
    f.write(f'static const char* const SWISS_ZONE[{MAP_H}] = {{\n')
    for y in range(MAP_H): f.write('    "' + ''.join(str(z) for z in zone[y]) + '",\n')
    f.write('};\n\n// Inside the Swiss border (C) or a neighbouring country (.).\n')
    f.write(f'static const char* const SWISS_BORDER[{MAP_H}] = {{\n')
    for y in range(MAP_H): f.write('    "' + ''.join('C' if swiss[y][x] else '.' for x in range(MAP_W)) + '",\n')
    f.write('};\n\n')
    f.write('enum SwissLandmarkKind { SL_CITY, SL_SHRINE, SL_RUIN, SL_WATERMILL, SL_TRADING_POST, SL_MONOLITH, SL_GOLD };\n')
    f.write('struct SwissLandmark { SwissLandmarkKind kind; int x, y; const char* name; };\n')
    f.write('// Cities first, in seating order: N players take the first N.\n')
    f.write('static const SwissLandmark SWISS_LANDMARKS[] = {\n')
    for name, lon, lat in CITIES:
        x, y = tl(lon, lat); f.write(f'    {{SL_CITY, {x}, {y}, "{name}"}},\n')
    for kind, name, lon, lat in SITES:
        x, y = tl(lon, lat); f.write(f'    {{SL_{kind}, {x}, {y}, "{name}"}},\n')
    f.write('};\n')
print('wrote', out_h)

if preview:
    from PIL import Image
    PAL = {'~': (40, 90, 200), '-': (90, 150, 220), '=': (150, 110, 60), '#': (190, 160, 110),
           '.': (110, 170, 80), ',': (140, 190, 90), '"': (160, 170, 110), '*': (150, 190, 100),
           '%': (220, 200, 90), 'T': (40, 110, 40), 'Y': (30, 80, 50), ':': (150, 145, 135),
           'o': (225, 225, 235), 'G': (190, 235, 255), '^': (110, 100, 100), 'n': (140, 130, 90),
           '|': (100, 140, 110), '$': (255, 215, 0)}
    S = 5
    img = Image.new('RGB', (MAP_W * S, MAP_H * S))
    px = img.load()
    for y in range(MAP_H):
        for x in range(MAP_W):
            r, g, b = PAL.get(T[y][x], (255, 0, 255))
            if not swiss[y][x]: r, g, b = (r + 2 * 90) // 3, (g + 2 * 90) // 3, (b + 2 * 90) // 3
            for yy in range(S):
                for xx in range(S): px[x * S + xx, y * S + yy] = (r, g, b)
    for name, lon, lat in CITIES:
        x, y = tl(lon, lat)
        for d in range(-3, 4):
            for (xx, yy) in ((x * S + 2 + d, y * S + 2), (x * S + 2, y * S + 2 + d)):
                if 0 <= xx < MAP_W * S and 0 <= yy < MAP_H * S: px[xx, yy] = (255, 0, 0)
    img.save(preview); print('preview', preview)
