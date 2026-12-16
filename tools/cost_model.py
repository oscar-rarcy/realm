# Cost-normalised melee matchup model (Lanchester square: HP*DPS/cost^2).
# Ignores range, morale, charges, formations — a first-order balance check.
# Keep the table in sync with STATS[] (globals.cpp), trainFoodCost and
# DMG_TABLE (combat.cpp). >1 = row beats column for equal resources.
U = {  # hp atk atkSpeed gold wood food armour dmgType
    'Militia':  (70, 8, 6, 50, 10, 20, 'L', 'S'),
    'Archer':   (45, 6, 7, 50, 25, 20, 'L', 'P'),
    'Knight':   (110, 14, 5, 110, 20, 40, 'A', 'S'),
    'Spearman': (55, 5, 7, 35, 20, 0, 'L', 'T'),
    'Crossbow': (60, 9, 9, 55, 45, 20, 'A', 'T'),
    'Hussar':   (80, 7, 6, 70, 15, 20, 'L', 'S'),
}
T = {'S': {'L': 100, 'A': 100}, 'P': {'L': 100, 'A': 60}, 'T': {'L': 75, 'A': 150}}

def dmg(a, b):
    raw = U[a][1] + (8 if a == 'Spearman' and b in ('Knight', 'Hussar') else 0) \
              + (3 if a == 'Crossbow' and U[b][6] == 'A' else 0)
    return max(1, raw * T[U[a][7]][U[b][6]] // 100)

def strength(a, b):
    A = U[a]; cost = A[3] + A[4] + A[5]
    return dmg(a, b) / A[2] * A[0] / cost ** 2

names = list(U)
print(f"{'':10}" + "".join(f"{n:>10}" for n in names))
for a in names:
    print(f"{a:10}" + "".join(f"{strength(a, b) / strength(b, a):10.2f}" for b in names))
