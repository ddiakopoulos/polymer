"""Headless captures of Polymer's apps and samples.

Every app reads --gl-debug, --frames N and --capture <png> through polymer::parse_app_args: it draws N frames with a
fixed 1/60 s timestep and no window input, writes the back buffer of frame N, exits 0, and exits non-zero when the
window closes early or an exception escapes. This script owns the per-executable manifest (working directory,
arguments, frame count, gate class) and launches one target at a time. Standard library only.

    python scripts/capture.py list                                   # the manifest, one JSON object per line
    python scripts/capture.py run gl-render [more names | all] --exe-dir <dir> [--out <dir>] [--timeout 120]
    python scripts/capture.py run gl-render --exe-dir <dir> --png <path> --log <path>

Each target prints one JSON result line: name, exit_code, timed_out, png, width, height, gl_errors, gl_summary,
wall_s, ok (exit 0, PNG written when expected, no [gl] error). The exe is run from a private copy
(<exe>_capture_<sha8>.exe) so a capture never locks the file the linker writes.

Gate classes (a caller such as plotter-2024's scripts/lab.py polymer applies them; max_de_p99 on a row overrides the caller's limit):
  pixel  deterministic: compare to a baseline capture of the same target
  smoke  output varies run to run (unseeded random, empty canvas without input): exit 0, non-blank, no GL errors
  exit   no capture: exit code and GL errors only
"""
import argparse, hashlib, json, os, re, shutil, struct, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# cwd is relative to the Polymer root and must resolve the target's assets: '../../assets/' literals need a
# directory two levels down, global_asset_dir finds the first 'assets' folder in the cwd or its 3 parents.
TARGETS = [
    dict(name='gl-render', frames=10, gate='pixel'),
    dict(name='gl-colormap', frames=4, gate='pixel'),
    dict(name='gl-render-texture', frames=10, gate='pixel'),
    dict(name='gl-camera-trajectory', frames=10, gate='pixel'),
    dict(name='gl-bvh', frames=10, gate='pixel'),
    dict(name='gl-debug-ui', frames=10, gate='pixel'),
    dict(name='engine-procedural-scene', frames=10, gate='pixel', max_de_p99=2.0),   # sky dither seeds from pbr_renderer's wall clock (sky_hosek_frag.glsl:55)
    dict(name='engine-procedural-material', frames=10, gate='smoke', cwd='samples/engine-procedural-material'),  # reads 'assets/' in its own folder;
    # smoke: u_time is pbr_renderer's own wall clock (renderer-pbr.cpp:594), not the app's fixed timestep
    dict(name='editor-pbr-grid', exe='polymer-scene-editor', frames=10, gate='pixel', max_de_p99=2.0, args=['--scene', '../../assets/scenes/pbr-grid/grid.json']),   # same sky dither
    dict(name='editor-dev-room', exe='polymer-scene-editor', frames=10, gate='pixel', args=['--scene', '../../assets/scenes/dev-room/dev-room.json']),
    dict(name='editor-pc4-materials', exe='polymer-scene-editor', frames=10, gate='pixel', args=['--scene', '../../assets/scenes/pc4-materials/pc4-materials.json']),
    # PC4 fixture: PBR (textured, two-sided open dome), Phong, bubble, cast_shadow false; IBL force_draw covers the sky dither
    dict(name='editor-material-preview', exe='polymer-scene-editor', frames=10, gate='pixel',
         args=['--scene', '../../assets/scenes/pbr-grid/grid.json', '--material-editor', 'pure-metallic']),   # the material window (panel hidden) captures itself
    dict(name='2dpt-cornell', exe='2d-pathtracer', frames=64, gate='pixel', args=['--scene', '../../apps/2dpt/scenes/cornell.json']),   # progressive;
    dict(name='2dpt-prism', exe='2d-pathtracer', frames=64, gate='pixel', args=['--scene', '../../apps/2dpt/scenes/prism.json']),       # seeded by frame index
    dict(name='waterfall-fft', frames=16, gate='pixel'),                      # idle mesh; TAA jitter by frame index
    dict(name='3dgs-viewer', frames=8, gate='pixel', cwd='build', args=['--test-scene']),   # the app exits itself at frame 8
    dict(name='3dgs-viewer-sort', exe='3dgs-viewer', frames=0, gate='exit', cwd='build', args=['--test-sort']),
    dict(name='editor-shader-gate', exe='polymer-scene-editor', frames=0, gate='exit', args=['--shader-gate']),   # assembler rules, every program and material variant
    dict(name='editor-gfx-gate', exe='polymer-scene-editor', frames=0, gate='exit', args=['--gfx-gate']),         # gfx-gl primitives read back with raw glGet*
    dict(name='engine-performance', frames=30, gate='smoke'),                 # unseeded random scene
    dict(name='gl-meshline', frames=30, gate='smoke'),
    dict(name='gl-obb', frames=10, gate='smoke'),
    dict(name='gl-octree-culling', frames=30, gate='smoke'),
    dict(name='gl-coulomb-gas', frames=60, gate='smoke'),
    dict(name='gl-galaxy', frames=60, gate='smoke'),
    dict(name='gl-particles-hull', frames=60, gate='smoke'),
    dict(name='radiance-cascades', frames=10, gate='smoke'),                  # empty canvas until painted
    dict(name='gl-spline-2d', frames=10, gate='smoke'),                       # empty canvas until clicked
]
SOURCES = {'2d-pathtracer': 'apps/2dpt', '3dgs-viewer': 'apps/3dgs-viewer', 'polymer-scene-editor': 'apps/editor', 'radiance-cascades': 'apps/radiance-cascades'}
for t in TARGETS:
    t.setdefault('exe', t['name'])
    t.setdefault('src', SOURCES.get(t['exe'], 'samples/' + t['exe']))   # compiled into the exe, besides libraries/
    t.setdefault('cwd', 'build/capture')
    t.setdefault('args', [])

RE_GL_ERROR = re.compile(r'^\[gl\] error ', re.M)
RE_GL_SUMMARY = re.compile(r'\[gl\] debug summary: errors=(\d+) warnings=(\d+) distinct=(\d+)')


def private_copy(exe):
    """One copy per binary hash next to the original (its DLLs resolve the same); older copies are removed.
    Waits out a link in progress (an exe modified seconds ago)."""
    for _ in range(30):
        if time.time() - os.path.getmtime(exe) > 3: break
        time.sleep(1)
    digest = hashlib.sha256()
    with open(exe, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''): digest.update(chunk)
    stem = os.path.splitext(os.path.basename(exe))[0]
    copy = os.path.join(os.path.dirname(exe), '%s_capture_%s.exe' % (stem, digest.hexdigest()[:8]))
    if not os.path.exists(copy):
        tmp = '%s.tmp.%d' % (copy, os.getpid())
        shutil.copyfile(exe, tmp)
        os.replace(tmp, copy)
    for old in os.listdir(os.path.dirname(exe)):
        if old.startswith(stem + '_capture_') and old.endswith('.exe') and old != os.path.basename(copy):
            try:
                os.remove(os.path.join(os.path.dirname(exe), old))
            except OSError:
                pass  # still running elsewhere
    return copy


def png_size(path):
    with open(path, 'rb') as f:
        head = f.read(24)
    if head[:8] != b'\x89PNG\r\n\x1a\n': return None, None
    return struct.unpack('>II', head[16:24])


def run_target(t, exe_dir, png, log, timeout):
    exe = os.path.abspath(os.path.join(exe_dir, t['exe'] + '.exe'))   # the app runs in another cwd
    result = dict(name=t['name'], exe=exe, cwd=t['cwd'], gate=t['gate'], frames=t['frames'], exit_code=None, timed_out=False,
                  png=png if t['frames'] else None, width=None, height=None, gl_errors=0, gl_summary=None, wall_s=None, ok=False)
    if not os.path.exists(exe):
        result['error'] = 'no exe (build the target first)'
        return result
    cwd = os.path.join(ROOT, t['cwd'].replace('/', os.sep))
    os.makedirs(cwd, exist_ok=True)
    argv = [private_copy(exe), '--gl-debug'] + t['args']
    if t['frames']:
        os.makedirs(os.path.dirname(os.path.abspath(png)), exist_ok=True)
        if os.path.exists(png): os.remove(png)
        argv += ['--frames', str(t['frames']), '--capture', os.path.abspath(png)]
    result['argv'] = argv
    t0 = time.time()
    with open(log, 'w', encoding='utf-8') as out:
        proc = subprocess.Popen(argv, cwd=cwd, stdout=out, stderr=subprocess.STDOUT)
        try:
            result['exit_code'] = proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            result['timed_out'] = True
    result['wall_s'] = round(time.time() - t0, 1)
    with open(log, encoding='utf-8', errors='replace') as f:
        text = f.read()
    result['gl_errors'] = len(RE_GL_ERROR.findall(text))
    summaries = RE_GL_SUMMARY.findall(text)
    result['gl_summary'] = [int(x) for x in summaries[-1]] if summaries else None
    if t['frames'] and os.path.exists(png): result['width'], result['height'] = png_size(png)
    result['ok'] = (result['exit_code'] == 0 and not result['timed_out'] and result['gl_errors'] == 0
                    and (not t['frames'] or result['width'] is not None))
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    sub.add_parser('list')
    r = sub.add_parser('run')
    r.add_argument('names', nargs='+', help="target names, or 'all'")
    r.add_argument('--exe-dir', required=True, help='directory holding <exe>.exe')
    r.add_argument('--out', default=os.path.join(ROOT, 'build', 'capture', 'out'))
    r.add_argument('--png', default='', help='exact PNG path (one target only)')
    r.add_argument('--log', default='', help='exact log path (one target only)')
    r.add_argument('--timeout', type=float, default=120)
    args = p.parse_args()
    if args.cmd == 'list':
        for t in TARGETS: print(json.dumps(t))
        return
    by_name = {t['name']: t for t in TARGETS}
    names = [t['name'] for t in TARGETS] if args.names == ['all'] else args.names
    unknown = [n for n in names if n not in by_name]
    if unknown: sys.exit('unknown target(s): %s' % ', '.join(unknown))
    if (args.png or args.log) and len(names) != 1: sys.exit('--png and --log take one target')
    failed = 0
    for n in names:
        png = args.png or os.path.join(args.out, n + '.png')
        log = args.log or os.path.join(args.out, n + '.log')
        os.makedirs(os.path.dirname(os.path.abspath(log)), exist_ok=True)
        result = run_target(by_name[n], args.exe_dir, png, log, args.timeout)
        failed += 0 if result['ok'] else 1
        print(json.dumps(result), flush=True)
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
