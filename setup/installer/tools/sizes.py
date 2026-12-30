"""Disk sizes of the setup's options: setup/sizes.json, the one place for them (see "Sizes of the options" in setup/README.md).

python -I sizes.py check                            what is out of date (also printed by build.py); exit code 1 if anything is
python -I sizes.py measure --game <game folder>     measures the HD textures, smooth shapes, HD movies and DLSS / FSR files
                                                    found there and writes them to sizes.json with their versions
python -I sizes.py measure --game <folder> --run <command ...>
                                                    runs the command (make_hd.py or make_movies.py for that folder) first and
                                                    also measures how much room its work files take at the worst moment

Sizes are in MB of 2^20 bytes, as Windows shows them, rounded up. "mb" stays on the disk, "work_mb" is needed on top of it
while the setup generates the files. The program files and the copied game data are not in the table: build.py measures the
first when it builds the setup, the setup itself the second in the player's installation.
"""
import argparse, hashlib, json, os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
SETUP = os.path.dirname(os.path.dirname(HERE))
TABLE = os.path.join(SETUP, "sizes.json")
MB = 2**20
SAMPLE_SECONDS = 1.0
MESH_OPTIONS = {1: "meshes1", 2: "meshes2"}
# option: files in the game folder, and the names of their pinned SHA-256 in OpenW3D.iss
VENDOR = {"dlss": {"nvngx_dlss.dll": "DlssSha"},
          "fsr": {"amd_fidelityfx_loader_vk.dll": "FsrLoaderSha", "amd_fidelityfx_upscaler_vk.dll": "FsrUpscalerSha"}}
# option: names of its values in OpenW3D.iss
DEFINES = {"hd": "HD", "meshes1": "MeshesL1", "meshes2": "MeshesL2", "movies": "Movies", "dlss": "Dlss", "fsr": "Fsr"}


def load(path=TABLE):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def mb(size):
    return -(-size // MB)


def tree_bytes(root, skip=()):
    """Bytes of the files below root, without the folders skip directly in it. Files may vanish while a generator runs."""
    total = 0
    for d, dirs, files in os.walk(root):
        if d == root:
            dirs[:] = [x for x in dirs if x not in skip]
        for f in files:
            try:
                total += os.path.getsize(os.path.join(d, f))
            except OSError:
                pass
    return total


def first_word(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read().split()[0]
    except (OSError, IndexError):
        return None


def current(setup=SETUP):
    """What each option is made from now: the generator's version, or the start of the vendor files' pinned SHA-256."""
    hd = int(first_word(os.path.join(setup, "hd", "hd_version.txt")))
    now = {"hd": hd, "meshes1": hd, "meshes2": hd, "movies": int(first_word(os.path.join(setup, "hd", "movies_version.txt")))}
    with open(os.path.join(setup, "installer", "OpenW3D.iss"), encoding="utf-8-sig") as f:
        iss = f.read()
    for option, files in VENDOR.items():
        now[option] = " ".join(re.search(rf'^#define {n} "([0-9a-f]{{64}})"', iss, re.M).group(1)[:16] for n in files.values())
    return now


def outdated(table, now):
    """One line per option whose size was measured for another version than the one the setup installs."""
    return [f"setup/sizes.json: {o} was measured for version {table.get(o, {}).get('version')}, the setup installs {v}"
            for o, v in now.items() if table.get(o, {}).get("version") != v]


def defines(table, program_bytes):
    """Arguments of the Inno Setup compiler."""
    out = [f"/DProgramMB={mb(program_bytes)}"]
    for option, name in DEFINES.items():
        out.append(f"/D{name}MB={table[option]['mb']}")
        if "work_mb" in table[option]:
            out.append(f"/D{name}WorkMB={table[option]['work_mb']}")
    return out


def hd_bytes(game):
    return tree_bytes(os.path.join(game, "Data", "HD"), ("meshes", "movies"))


def movies_bytes(game):
    return tree_bytes(os.path.join(game, "Data", "HD", "movies"))


def peaks(game, command):
    """Runs the command; returns its exit code and the most bytes the HD textures and the movies took with their work files."""
    top = {"hd": 0, "movies": 0}
    p = subprocess.Popen(command)
    while True:
        rc = p.poll()
        top["hd"] = max(top["hd"], hd_bytes(game) + tree_bytes(os.path.join(game, "_hd_work")))
        top["movies"] = max(top["movies"], movies_bytes(game) + tree_bytes(os.path.join(game, "_movies_work")))
        if rc is not None:
            return rc, top
        time.sleep(SAMPLE_SECONDS)


def measure(game, now, setup=SETUP):
    """Bytes of the complete, current parts in the game folder, by option. The others are left out."""
    hd = os.path.join(game, "Data", "HD")
    found = {}
    with open(os.path.join(setup, "hd", "hd_recipe.json"), encoding="utf-8") as f:
        recipe = json.load(f)
    if first_word(os.path.join(hd, "version.txt")) == str(now["hd"]):
        files = [f"{s}.dds" for s in recipe["hd"]] + [f"hud/{s}.dds" for s in recipe.get("hud", ())]
        files += [f"materials/{s}_mat.png" for s in recipe["materials"]]
        missing = [f for f in files if not os.path.isfile(os.path.join(hd, f))]
        if missing:
            print(f"HD textures left out: {len(missing)} files are missing")
        else:
            found["hd"] = hd_bytes(game)
    try:
        with open(os.path.join(hd, "meshes", "meshes.json"), encoding="utf-8") as f:
            meshes = json.load(f)
    except OSError:
        meshes = {}
    if meshes.get("version") == now["hd"] and meshes.get("level") in MESH_OPTIONS:
        found[MESH_OPTIONS[meshes["level"]]] = tree_bytes(os.path.join(hd, "meshes"))
    if first_word(os.path.join(hd, "movies", "version.txt")) == str(now["movies"]):
        found["movies"] = movies_bytes(game)
    for option, files in VENDOR.items():
        paths = [os.path.join(game, f) for f in files]
        if all(map(os.path.isfile, paths)):
            sha = []
            for p in paths:
                with open(p, "rb") as f:
                    sha.append(hashlib.file_digest(f, "sha256").hexdigest()[:16])
            if " ".join(sha) == now[option]:
                found[option] = sum(map(os.path.getsize, paths))
    return found


def update(table, found, now, top=None):
    """Puts the measured sizes into the table. Without a watched run the room for work files stays as it was measured before."""
    for option, size in found.items():
        entry = {"version": now[option], "mb": mb(size)}
        if option in ("hd", "movies"):
            if top and top[option] > size:
                entry["work_mb"] = mb(top[option] - size)
            elif "work_mb" in table.get(option, {}):
                entry["work_mb"] = table[option]["work_mb"]
            else:
                print(f"{option} left out: no run was watched yet, its work files are unknown (--run)")
                continue
        table[option] = entry
        print(f"{option}: {entry}")
    return table


def main():
    ap = argparse.ArgumentParser(description="Disk sizes of the setup's options (setup/sizes.json)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("check")
    m = sub.add_parser("measure")
    m.add_argument("--game", required=True)
    m.add_argument("--table", default=TABLE)
    m.add_argument("--run", nargs=argparse.REMAINDER)
    a = ap.parse_args()
    now = current()
    if a.cmd == "check":
        lines = outdated(load(), now)
        print("\n".join(lines) or "sizes.json is up to date")
        return 1 if lines else 0
    top = None
    if a.run:
        rc, top = peaks(a.game, a.run)
        if rc:
            print(f"the command failed (exit code {rc}); nothing written")
            return 1
    table = load(a.table) if os.path.isfile(a.table) else {}
    update(table, measure(a.game, now), now, top)
    with open(a.table, "w", encoding="utf-8", newline="\n") as f:
        json.dump(table, f, indent=1)
        f.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
