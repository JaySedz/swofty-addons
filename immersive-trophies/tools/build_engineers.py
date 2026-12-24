# Writes assets/season_engineers.json: python tools/build_engineers.py <installed addons folder> <launcher source>\tools
#
# The podium loads the winning team's lead engineer from a file named after the team's kit:
# careerhub/lead_engineer/<year>-<livery_name>. A season addon that gives its teams kit names of their own (sw08_ferrari)
# has no file under that name, so nobody comes for the constructors' trophy. This reads the teams of every installed
# addon and registers the missing names on the file of the stock team each one is made from. The launcher skips a name
# that already exists, and a name no installed season uses is never loaded.
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = os.environ.get('F1_25', r'E:\Steam\steamapps\common\F1 25')
DIR = 'animation_package/scenes/careerhub/lead_engineer/'
OUT = os.path.join(HERE, 'assets', 'season_engineers.json')
# Kit names an addon's plugin sets while the game runs, so no team row shows them: name -> stock file.
AT_RUNTIME = {'2026-gm_cadillac': '2026-cadillac'}  # the 12th team of swofty.swofty-seasons-progressive


def stock_rows(tools):
    sys.path.insert(0, tools)
    import gamedb  # the launcher's reader for the game database
    path = os.path.join(GAME, 'game_package', 'gamedatabases', 'gamedatabases.2025.bin')
    with open(path, 'rb') as f:
        rows = {r.key: r for r in gamedb.read(f.read())}

    def get(name):
        r = rows.get(gamedb.fnv1a64(name))
        return r.value.decode('utf8', 'replace') if r else None

    def table(base, count, fields):
        for i in range(count):
            label = get(f'{base}{i}._metadata_')
            if label:
                yield label, [get(f'{base}{i}.{f}') for f in fields]

    teams = dict(table('entrants.teams.team_', 500, ['livery_name', 'animation_set']))
    sets = dict(table('entrants.animation.driver_animation_sets.driver_animation_set_', 15,
                      ['year_prefix', 'team_livery_format']))
    return teams, sets


def find_ops(node):
    if isinstance(node, dict):
        if 'op' in node:
            yield node
        node = node.values()
    elif not isinstance(node, list):
        return
    for v in node:
        yield from find_ops(v)


def addon_teams(folder):
    """(livery_name or None, stock team, animation set or None) of each team an addon adds, and the names it registers"""
    teams, names = [], set()
    for root, _, files in os.walk(folder):
        for f in files:
            if not f.endswith('.json') or f == '.swofty-files.json':
                continue
            with open(os.path.join(root, f), encoding='utf8', errors='replace') as fh:
                text = fh.read()
            names |= set(re.findall(r'"group"\s*:\s*"[^"]*lead_engineer/([^"]+)\.assetgroup"', text))
            if 'team.identity' not in text and 'entrants.teams' not in text:
                continue
            try:
                data = json.loads(text)
            except ValueError:
                continue
            if isinstance(data, dict):
                for t in (data.get('team.identity') or {}).values():
                    if str(t.get('donor')).startswith('game/'):
                        teams.append((t.get('livery_name'), t['donor'][5:], None))
            for op in find_ops(data):
                donor = re.search(r'_metadata_=([^\]]+)\]', str(op.get('from')))
                if op.get('table') == 'entrants.teams' and donor:
                    row = op.get('set') or {}
                    teams.append((row.get('livery_name'), donor[1], row.get('animation_set')))
    return teams, names


def main(addons, tools):
    stock, sets = stock_rows(tools)
    files = {f[:-4] for f in os.listdir(os.path.join(GAME, '2025_asset_groups', DIR)) if f.endswith('.erp')}

    def kit(livery, animation_set):
        year, fmt = sets[animation_set]
        return fmt.replace('[YEAR]', year).replace('[LIVERY]', livery)

    found, taken = {}, set()
    for addon in sorted(os.listdir(addons)):
        folder = os.path.join(addons, addon)
        if addon == 'sedz.immersive-trophies' or not os.path.isdir(folder):
            continue
        teams, names = addon_teams(folder)
        taken |= names
        new = 0
        for livery, donor, animation_set in teams:
            if donor not in stock:
                print(f'{addon}: {livery}: unknown stock team {donor}')
                continue
            name = kit(livery or stock[donor][0], animation_set or stock[donor][1])
            if name in files or name in names:
                continue
            source = kit(*stock[donor])
            if source not in files:
                sys.exit(f'{addon}: {name}: {source} has no engineer file')
            if found.setdefault(name, source) != source:
                sys.exit(f'{addon}: {name} is already on {found[name]}')
            new += 1
        if new:
            print(f'{addon}: {new} teams')
    for name, source in AT_RUNTIME.items():
        found.setdefault(name, source)
    group = 'asset_groups/' + DIR + '%s.assetgroup'
    ops = [{'op': 'group.register', 'group': group % n, 'erps': ['2025_asset_groups/' + DIR + s + '.erp'],
            'template': group % s} for n, s in sorted(found.items()) if n not in taken]
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, 'w', encoding='utf8', newline='\n') as f:
        json.dump({'schema_version': 1, 'ops': ops}, f, indent=1)
        f.write('\n')
    print(f'{len(ops)} engineers -> {OUT}')


if __name__ == '__main__':
    main(*sys.argv[1:3])
