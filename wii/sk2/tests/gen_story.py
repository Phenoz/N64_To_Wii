#!/usr/bin/env python3
"""Write the story race tests from race-1p.txt: its menus, then the game mode
(story) and the level written before the race loads, so every course and boss is
reached without playing the story up to it. Run it again after changing it."""
import os
D = os.path.dirname(os.path.abspath(__file__))
base = [l for l in open(D + '/race-1p.txt').read().split('\n')[1:] if l and not l.startswith('shot')]
menu = [l for l in base if int(l.split()[1]) < 2090]
ride = [l for l in base if int(l.split()[1]) >= 2090]
SHOTS = [2200, 2260, 2320, 2440, 2560, 2680, 2800, 2920, 3040]
TESTS = {
    0: ('story-sunny-mountain', 'Sunny Mountain'),
    1: ('story-turtle-island', 'Turtle Island'),
    2: ('story-jingle-town', 'Jingle Town'),
    3: ('boss-jingle-town', 'Jingle Town Boss'),
    4: ('story-wendys-house', "Wendy's House"),
    5: ('story-lindas-castle', "Linda's Castle"),
    6: ('story-crazy-jungle', 'Crazy Jungle'),
    7: ('boss-crazy-jungle', 'Crazy Jungle Boss'),
    8: ('story-starlight-highway', 'Starlight Highway'),
    9: ('story-haunted-house', 'Haunted House'),
    10: ('story-ice-land', 'Ice Land'),
    11: ('boss-ice-land', 'Ice Land Boss'),
    12: ('speed-cross', 'Snowboard Street Speed Cross'),
    13: ('shot-cross', 'Snowboard Street Shot Cross'),
    14: ('x-cross', 'X Cross'),
    15: ('training', 'Training'),
}
for level, (name, what) in TESTS.items():
    lines = ['# covers: story mode: %s, start and first stretch (Battle menus; gGameSessionContext\'s game mode '
             'and level poked before the race loads; written by gen_story.py)' % what]
    lines += menu + ['poke %d 802590d4 000000%02x' % (f, level) for f in (2090, 2095, 2100, 2105)] + ride
    lines += ['press %d 3 A' % f for f in range(2910, 3040, 60)] + ['shot %d' % s for s in SHOTS]
    open('%s/%s.txt' % (D, name), 'w').write('\n'.join(lines) + '\n')

# ride-*: the same start, then the computer rides for the player (racers[0].isCpuControlled,
# the same address on both sides), so a whole lap of the course goes by, the lift too.
for level, (name, what) in TESTS.items():
    if not name.startswith('story-') and name != 'x-cross':
        continue
    lines = ['# covers: story mode: %s ridden by the computer in the player\'s place (isCpuControlled poked): '
             'a lap and more, tunnels, the lift (written by gen_story.py)' % what]
    lines += menu + ['poke %d 802590d4 000000%02x' % (f, level) for f in (2090, 2095, 2100, 2105)] + ride
    lines += ['pokeb 2200 8025a62a 1'] + ['shot %d' % s for s in range(2500, 6001, 140)]
    open('%s/ride-%s.txt' % (D, name.replace('story-', '')), 'w').write('\n'.join(lines) + '\n')
