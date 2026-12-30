"""Upscales the cutscene movies of the player's own C&C Renegade, on the player's PC (setup option "HD cutscene movies").

usage: python -I make_movies.py --game "<target folder>" [--progress <file>] [--only R_L01,R_Intro] [--keep-work]
                                [--moviehd <moviehd.exe>] [--esrgan <realesrgan-ncnn-vulkan>] [--scale 2] [--quality 2]

Reads <game>/Data/Movies/*.BIK (Bink, 800 x 600, 15 pictures a second) and writes
  <game>/Data/HD/movies/<name>.mkv      the movie at twice the size: MPEG-4 video, the original sound as FLAC, same
                                        frame rate and length (the game plays it instead of the .BIK, option HD movies)
  <game>/Data/HD/movies/movies.json     the files this generator made (the uninstaller removes only these)
  <game>/Data/HD/movies/version.txt     movies_version.txt of this generator, written last
Work files go to <game>/_movies_work (deleted at the end; a rerun after an interruption keeps the movies finished so far).

Each picture is upscaled 4x with 4xLSDIRCompactC3 (the model of the HD textures' natural surfaces: it removes the Bink
blocks without inventing detail) and scaled down to twice the size with Lanczos. moviehd (Code/MovieHD, next to the game's
FFmpeg DLLs) decodes the Bink files and encodes the result; nothing else is needed and nothing from the game is shipped.
Decoding, upscaling and scaling down with encoding run at the same time, and the graphics card sets the pace: on an RTX 5060 Ti
a whole run takes 21 minutes (14 movies, 21,780 pictures, 24 minutes of film; 0.06 s a picture). The movies take about 1.7 GB;
about 2 GB must be free while it runs (measured, setup/sizes.json), 2.6 GB where the upscaler saves no good JPEGs (Wine), which
also takes about twice as long.

Prints "PROGRESS <done> <total> <stage>" lines (also written to --progress <file>, last line only).
Exit code 0: done. 2: no usable Vulkan GPU for the upscaler (nothing written). 1: error.
"""
import argparse, collections, concurrent.futures, json, os, queue, shutil, subprocess, sys, threading

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_hd  # noqa: E402  (upscaler runner, GPU probe, progress lines)

with open(os.path.join(HERE, 'movies_version.txt')) as _f:
    VERSION = int(_f.read().split()[0])

# The movies of the game (Data/Movies); others in the folder are left alone.
MOVIES = ['EA_WW', 'R_Intro', 'R_L01', 'R_L02', 'R_L03', 'R_L04', 'R_L05', 'R_L06', 'R_L07', 'R_L08', 'R_L09', 'R_L10',
          'R_L11', 'R_Finale']
ESRGAN_ARGS = ['-j', '2:2:8']   # 8 threads save the large pictures, so the graphics card does not wait for them
# Formats of the upscaled pictures (upscaled_format picks one) and the pictures per upscaler run. Saving a PNG of 3200 x 2400
# takes 0.7 s of processor time, a JPEG of quality 100 under 0.2 s; scaled down to twice the size the two differ by at most
# 3 of 255 levels (54 dB). 120 JPEGs are about 340 MB, 60 PNGs about 470 MB.
CHUNK = {'jpg': 120, 'png': 60}
NEED_MB = 2000                  # free disk space for the movies and the work files (setup/sizes.json)
NEED_PNG_MB = 2600              # the same with PNGs


def moviehd_info(moviehd, path):
    out = subprocess.run([moviehd, 'info', path], capture_output=True, text=True, stdin=subprocess.DEVNULL,
                         creationflags=make_hd.NO_WINDOW if os.name == 'nt' else 0)
    if out.returncode:
        raise RuntimeError(f'moviehd info {os.path.basename(path)}: {out.stderr.strip()}')
    w, h, num, den, frames = (int(v) for v in out.stdout.split())
    return w, h, num, den, frames


def find_movies(game, only):
    d = os.path.join(game, 'Data', 'Movies')
    found = {}
    if os.path.isdir(d):
        for f in os.listdir(d):
            stem, ext = os.path.splitext(f)
            if ext.lower() == '.bik':
                found[stem.lower()] = os.path.join(d, f)
    names = [m for m in MOVIES if m.lower() in found and (not only or m.lower() in only)]
    return [(m, found[m.lower()]) for m in names]


def read_state(path):
    try:
        with open(path) as f:
            s = json.load(f)
        return set(s.get('done', [])) if s.get('version') == VERSION else set()
    except (OSError, ValueError):
        return set()


def write_json(path, data):
    with open(path + '.tmp', 'w') as f:
        json.dump(data, f, indent=1)
    os.replace(path + '.tmp', path)


def upscaled_format(work):
    """jpg if this upscaler saves JPEGs of quality 100, else png. The Windows upscaler leaves the saving to Windows' own
    encoder; Wine's ignores the quality it asks for and saves with 75."""
    d_in, d_out = os.path.join(work, 'format_in'), os.path.join(work, 'format_out')
    for d in (d_in, d_out):
        shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d_in)
    y, x = np.mgrid[0:32, 0:32]
    Image.fromarray(np.dstack([x * 8, y * 8, x * 4 + y * 4]).astype(np.uint8), 'RGB').save(os.path.join(d_in, 'probe.png'))
    try:
        if make_hd.esrgan(d_in, d_out, ['-j', '1:1:1'], os.path.join(work, 'esrgan.log'), retries=0, net=make_hd.LSDIR, fmt='jpg'):
            return 'png'
        with Image.open(os.path.join(d_out, 'probe.jpg')) as im:
            return 'jpg' if max(max(t) for t in im.quantization.values()) <= 2 else 'png'
    except (OSError, ValueError, AttributeError):
        return 'png'
    finally:
        for d in (d_in, d_out):
            shutil.rmtree(d, ignore_errors=True)


def in_order(pool, fn, items, ahead):
    """fn of every item, computed in the pool, in order, at most ahead results waiting (pool.map would hold them all)."""
    waiting = collections.deque()
    for item in items:
        waiting.append(pool.submit(fn, item))
        if len(waiting) >= ahead:
            yield waiting.popleft().result()
    while waiting:
        yield waiting.popleft().result()


def upscale_movie(name, bik, out_path, work, moviehd, scale, quality, prog, log, fmt='jpg'):
    """Decodes, upscales and encodes one movie into out_path (written as .part, renamed at the end)."""
    w, h, _, _, _ = moviehd_info(moviehd, bik)
    W, H = w * scale, h * scale
    frame_bytes = w * h * 3
    part = out_path + '.part'
    flags = make_hd.NO_WINDOW if os.name == 'nt' else 0
    with open(log, 'ab') as lf:
        dec = subprocess.Popen([moviehd, 'decode', bik], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=lf,
                               creationflags=flags)
        enc = subprocess.Popen([moviehd, 'encode', bik, part, str(W), str(H), str(quality)], stdin=subprocess.PIPE,
                               stdout=lf, stderr=lf, creationflags=flags)
    workers = max(2, min(8, os.cpu_count() or 2))
    pool = concurrent.futures.ThreadPoolExecutor(max_workers=workers)
    chunks = queue.Queue(maxsize=1)     # decoded chunks waiting for the upscaler
    done_q = queue.Queue(maxsize=1)     # upscaled chunks waiting for the encoder
    errors = []

    def save(path, data):
        Image.frombuffer('RGB', (w, h), data, 'raw', 'RGB', 0, 1).save(path, compress_level=1)

    def producer():
        try:
            k = 0
            while True:
                frames = []
                while len(frames) < CHUNK[fmt]:
                    data = dec.stdout.read(frame_bytes)
                    if len(data) < frame_bytes:
                        break
                    frames.append(data)
                if not frames:
                    break
                d = os.path.join(work, f'{name}_{k:04d}_in')
                shutil.rmtree(d, ignore_errors=True)
                os.makedirs(d)
                list(pool.map(lambda i: save(os.path.join(d, f'{i:04d}.png'), frames[i]), range(len(frames))))
                chunks.put((k, d, len(frames)))
                k += 1
        except Exception as e:      # noqa: BLE001  (reported by the main thread)
            errors.append(e)
        finally:
            chunks.put(None)

    def load(path):
        with Image.open(path) as im:
            data = np.asarray(im.convert('RGB').resize((W, H), Image.LANCZOS), dtype=np.uint8).tobytes()
        os.remove(path)         # makes room for the next pictures
        return data

    def consumer():
        try:
            while True:
                item = done_q.get()
                if item is None:
                    break
                d_out, n = item
                for data in in_order(pool, load, [os.path.join(d_out, f'{i:04d}.{fmt}') for i in range(n)], 2 * workers):
                    enc.stdin.write(data)
                shutil.rmtree(d_out, ignore_errors=True)
        except Exception as e:      # noqa: BLE001
            errors.append(e)
            for _ in iter(lambda: done_q.get() is not None, False):
                pass

    tp = threading.Thread(target=producer, daemon=True)
    tc = threading.Thread(target=consumer, daemon=True)
    tp.start()
    tc.start()
    try:
        while not errors:
            item = chunks.get()
            if item is None:
                break
            k, d_in, n = item
            d_out = d_in[:-3] + '_out'
            shutil.rmtree(d_out, ignore_errors=True)
            missing = make_hd.esrgan(d_in, d_out, ESRGAN_ARGS, log, tick=lambda s: prog(name, s), checker=pool,
                                     net=make_hd.LSDIR, fmt=fmt)
            if missing:
                raise RuntimeError(f'{name}: the upscaler made no picture for {len(missing)} frames')
            shutil.rmtree(d_in, ignore_errors=True)
            done_q.put((d_out, n))
    finally:
        done_q.put(None)
        tc.join()
        tp.join(timeout=5)
        pool.shutdown()
        try:
            enc.stdin.close()
        except OSError:
            pass
        rc_enc = enc.wait()
        if dec.poll() is None:
            dec.kill()
        rc_dec = dec.wait()
    if errors:
        raise errors[0]
    if rc_dec or rc_enc:
        raise RuntimeError(f'{name}: moviehd failed (decode {rc_dec}, encode {rc_enc}), see {log}')
    os.replace(part, out_path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--game', required=True)
    ap.add_argument('--progress')
    ap.add_argument('--only', default='')
    ap.add_argument('--keep-work', action='store_true')
    ap.add_argument('--moviehd')
    ap.add_argument('--esrgan')
    ap.add_argument('--scale', type=int, default=2, choices=(1, 2, 3, 4))
    ap.add_argument('--quality', type=int, default=2)
    a = ap.parse_args()
    game = os.path.abspath(a.game)
    moviehd = a.moviehd or os.path.join(game, 'moviehd.exe')
    if a.esrgan:
        make_hd.ESRGAN = os.path.abspath(a.esrgan)
    if not os.path.isfile(moviehd):
        print(f'moviehd not found: {moviehd}', flush=True)
        return 1
    only = {s.strip().lower() for s in a.only.split(',') if s.strip()}
    movies = find_movies(game, only)
    if not movies:
        print('no movies found in Data/Movies', flush=True)
        return 1

    out_dir = os.path.join(game, 'Data', 'HD', 'movies')
    work = os.path.join(game, '_movies_work')
    os.makedirs(out_dir, exist_ok=True)
    os.makedirs(work, exist_ok=True)
    state_path = os.path.join(work, 'state.json')
    done = read_state(state_path)
    try:
        with open(os.path.join(out_dir, 'version.txt')) as f:
            if int(f.read().split()[0]) == VERSION:      # a finished run of this version: its movies are current
                done |= {m for m, _ in movies if os.path.isfile(os.path.join(out_dir, m + '.mkv'))}
    except (OSError, ValueError, IndexError):
        pass
    done = {m for m in done if os.path.isfile(os.path.join(out_dir, m + '.mkv'))}
    todo = [(m, p) for m, p in movies if m not in done]

    log = os.path.join(work, 'movies.log')
    if todo:
        free_mb = shutil.disk_usage(game).free // 2**20
        if free_mb < NEED_MB:
            print(f'not enough free disk space: {NEED_MB} MB needed, {free_mb} MB free', flush=True)
            return 1
        if not make_hd.gpu_check(work):
            print('HD movies skipped: the upscaler (Real-ESRGAN ncnn-vulkan) found no usable Vulkan GPU.', flush=True)
            shutil.rmtree(work, ignore_errors=True)
            return 2
        fmt = upscaled_format(work)
        print(f'upscaled pictures as {fmt}', flush=True)
        if fmt == 'png' and free_mb < NEED_PNG_MB:
            print(f'not enough free disk space: {NEED_PNG_MB} MB needed, {free_mb} MB free', flush=True)
            return 1

    prog = make_hd.Progress(a.progress)
    counts = {m: moviehd_info(moviehd, p)[4] for m, p in todo}
    prog.total = max(1, sum(counts.values()))
    prog.set(0, todo[0][0] if todo else 'movies')
    for m, p in todo:
        before = prog.done
        upscale_movie(m, p, os.path.join(out_dir, m + '.mkv'), work, moviehd, a.scale, a.quality,
                      lambda stage, s: prog(stage, s), log, fmt)
        prog.set(before + counts[m], m)
        done.add(m)
        write_json(state_path, {'version': VERSION, 'done': sorted(done)})
        print(f'{m}: done', flush=True)

    made = sorted(m + '.mkv' for m in done)
    write_json(os.path.join(out_dir, 'movies.json'), made)
    with open(os.path.join(out_dir, 'version.txt'), 'w') as f:
        f.write(f'{VERSION}\n')
    if not a.keep_work:
        shutil.rmtree(work, ignore_errors=True)
    prog.set(prog.total, 'movies')
    return 0


if __name__ == '__main__':
    sys.exit(main())
