# Shared projection for the Switzerland map: game tile (x, y) <-> lon/lat.
# Equirectangular around 46.8N (x scaled by cos(lat)), 2.12 km per tile,
# Switzerland's bounding box centred in the 180x110 map.
import math
MAP_W, MAP_H = 180, 110
LON0, LAT0, LON1, LAT1 = 5.954809, 45.820718, 10.466627, 47.801166   # CH bbox (Natural Earth)
KM_PER_TILE = 2.12
KM_PER_DEG_LAT = 111.32
KM_PER_DEG_LON = 111.32 * math.cos(math.radians((LAT0 + LAT1) / 2))
DLON = KM_PER_TILE / KM_PER_DEG_LON
DLAT = KM_PER_TILE / KM_PER_DEG_LAT
CX, CY = (LON0 + LON1) / 2, (LAT0 + LAT1) / 2

def tile_to_lonlat(fx, fy):
    """fx, fy: continuous tile coords (tile centre = x + 0.5)."""
    return CX + (fx - MAP_W / 2) * DLON, CY - (fy - MAP_H / 2) * DLAT

def lonlat_to_tile(lon, lat):
    return (lon - CX) / DLON + MAP_W / 2, (CY - lat) / DLAT + MAP_H / 2
