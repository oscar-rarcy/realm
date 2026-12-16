# Real elevation for the Switzerland map: AWS Terrain Tiles (Mapzen
# "terrarium" PNGs, zoom 10, ~105 m/pixel at 47N; sources incl. SRTM and
# EU-DEM). Samples a 5x5 grid inside every game tile and writes
# min/mean/max metres per tile to <out.json>.
#   python3 fetch_dem.py <cache_dir> <out.json>
import json, math, os, subprocess, sys
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from grid import MAP_W, MAP_H, tile_to_lonlat
Z, SUB = 10, 5
cache, out_path = sys.argv[1], sys.argv[2]
os.makedirs(cache, exist_ok=True)

def merc(lon, lat):            # -> global pixel coords at zoom Z
    n = 256 * 2 ** Z
    x = (lon + 180) / 360 * n
    y = (1 - math.log(math.tan(math.radians(lat)) + 1 / math.cos(math.radians(lat))) / math.pi) / 2 * n
    return x, y

tiles = {}
def tile(tx, ty):
    if (tx, ty) not in tiles:
        p = f'{cache}/{Z}_{tx}_{ty}.png'
        if not os.path.exists(p):
            url = f'https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{Z}/{tx}/{ty}.png'
            subprocess.run(['curl', '-sf', '-m', '60', '-o', p, url], check=True)
        tiles[(tx, ty)] = Image.open(p).convert('RGB').load()
    return tiles[(tx, ty)]

def elev(lon, lat):
    px, py = merc(lon, lat)
    tx, ty, ix, iy = int(px // 256), int(py // 256), int(px % 256), int(py % 256)
    r, g, b = tile(tx, ty)[ix, iy]
    return r * 256 + g + b / 256 - 32768

grid = []
for y in range(MAP_H):
    row = []
    for x in range(MAP_W):
        hs = [elev(*tile_to_lonlat(x + (sx + 0.5) / SUB, y + (sy + 0.5) / SUB))
              for sy in range(SUB) for sx in range(SUB)]
        row.append([round(min(hs)), round(sum(hs) / len(hs)), round(max(hs))])
    grid.append(row)
    if y % 10 == 0: print('row', y, 'tiles cached', len(tiles), flush=True)
json.dump(grid, open(out_path, 'w'))
print('done', out_path)
