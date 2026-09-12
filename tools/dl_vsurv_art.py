"""Download the Kenney "Topdown Shooter" (CC0) pieces we need for the VS-style mode.

Characters are individually named files; floor tiles are numbered, so a batch of
candidates is fetched and then identified with the vision model.
"""
import os
import urllib.parse
import urllib.request

RAW = "https://raw.githubusercontent.com/ETdoFresh/kenney.nl/master/topdown-shooter/PNG/"
# art lives at <workspace>/vs_src_art/topdown, same place make_vsurv_assets.py reads
OUT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                   "..", "..", "..", "vs_src_art", "topdown"))


def get(rel, name):
    url = RAW + urllib.parse.quote(rel)
    dst = os.path.join(OUT, name)
    if os.path.exists(dst) and os.path.getsize(dst) > 0:
        return os.path.getsize(dst)
    with urllib.request.urlopen(url, timeout=60) as r:
        data = r.read()
    open(dst, "wb").write(data)
    return len(data)


CHARS = [
    ("Survivor 1/survivor1_stand.png", "survivor_stand.png"),
    ("Survivor 1/survivor1_hold.png", "survivor_hold.png"),
    ("Survivor 1/survivor1_gun.png", "survivor_gun.png"),
    ("Zombie 1/zoimbie1_stand.png", "zombie_stand.png"),
    ("Zombie 1/zoimbie1_hold.png", "zombie_hold.png"),
    ("Man Blue/manBlue_stand.png", "man_stand.png"),
    ("Man Brown/manBrown_stand.png", "manbrown_stand.png"),
    ("Man Old/manOld_stand.png", "manold_stand.png"),
    ("Woman Green/womanGreen_stand.png", "woman_stand.png"),
    ("Hitman 1/hitman1_stand.png", "hitman_stand.png"),
    ("Soldier 1/soldier1_stand.png", "soldier_stand.png"),
    ("Robot 1/robot1_stand.png", "robot_stand.png"),
]

if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    for rel, name in CHARS:
        try:
            print("%7d  %s" % (get(rel, name), name))
        except Exception as e:
            print("   FAIL %s: %s" % (name, e))
    ok = 0
    for i in range(1, 61):
        name = "tile_%02d.png" % i
        try:
            get("Tiles/" + name, name)
            ok += 1
        except Exception as e:
            print("   FAIL %s: %s" % (name, e))
    print("tiles fetched: %d" % ok)
