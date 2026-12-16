# Summarise tools/civ_matrix.sh output: win rate of each civ vs each other
# civ (both seat orders pooled), plus how often the side with the bigger
# army at minute 4 / 8 went on to win (momentum / snowball check).
import re, glob, sys, os
from collections import defaultdict
NAMES = ['Freeholders', 'Fenlanders', 'Hillfolk', 'Marchers']
W = defaultdict(int); N = defaultdict(int); tot = defaultdict(lambda: [0, 0])
mom = {4: [0, 0], 8: [0, 0]}; stuck = defaultdict(int); seats = defaultdict(int)
for f in glob.glob(sys.argv[1] + '/c*-*-s*.txt'):
    a, b = map(int, re.match(r'c(\d)-(\d)-s', os.path.basename(f)).groups())
    t = open(f).read()
    win = int(re.search(r'winner=(-?\d+)', t).group(1))
    for civ, seat in ((a, 0), (b, 1)):
        seats[civ] += 1
        m = re.search(r'P%d .*?era=(\w+)' % (seat + 1), t)
        if m and m.group(1) == 'Hamlet': stuck[civ] += 1
    if win not in (0, 1): continue
    wc, lc = (a, b) if win == 0 else (b, a)
    W[(wc, lc)] += 1; N[(a, b)] += 1; N[(b, a)] += 1
    tot[wc][0] += 1; tot[wc][1] += 1; tot[lc][1] += 1
    arm = re.search(r'armies (.*)', t).group(1).split()
    for minute, idx in ((4, 1), (8, 3)):
        if idx < len(arm):
            x, y = map(int, arm[idx].split('/'))
            if x != y:
                mom[minute][1] += 1
                if (x > y) == (win == 0): mom[minute][0] += 1
print('row beats column (decided duels, both seat orders pooled)')
print(f"{'':12}" + ''.join(f'{n:>12}' for n in NAMES))
for i in range(4):
    print(f'{NAMES[i]:12}' + ''.join(
        f"{'-':>12}" if i == j else f'{W[(i,j)]:>5}/{W[(i,j)]+W[(j,i)]:<6}' for j in range(4)))
print('overall:', ', '.join(f'{NAMES[c]} {tot[c][0]}/{tot[c][1]} ({100*tot[c][0]//max(1,tot[c][1])}%)' for c in range(4)))
print('ended still in Hamlet:', ', '.join(f'{NAMES[c]} {stuck[c]}/{seats[c]}' for c in range(4)))
for m, (k, n) in mom.items():
    print(f'bigger army at minute {m} won: {k}/{n} ({100*k//max(1,n)}%)')
