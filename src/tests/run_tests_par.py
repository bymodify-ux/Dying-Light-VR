"""The same suite as run_tests.bat (every *_test.cpp, cl /W4 /std:c++17, one exe each, run from this folder), several at a time.

    python run_tests_par.py [--out FOLDER] [--jobs N] [--binds GOLDEN] [--only TEXT]

--jobs defaults to half the logical cores, so another build can run beside it. Exit code = failed + build-failed, as the .bat's.
"""
import argparse, glob, os, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def vc_env():
    """The environment vcvars64.bat makes, asked for once."""
    vswhere = os.path.join(os.environ['ProgramFiles(x86)'], 'Microsoft Visual Studio', 'Installer', 'vswhere.exe')
    vs = subprocess.run([vswhere, '-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
                         '-property', 'installationPath'], capture_output=True, text=True, check=True).stdout.strip()
    bat = os.path.join(vs, 'VC', 'Auxiliary', 'Build', 'vcvars64.bat')
    out = subprocess.run('call "%s" >nul 2>&1 && set' % bat, shell=True, capture_output=True, text=True, check=True).stdout
    return dict(line.split('=', 1) for line in out.splitlines() if '=' in line)


def cl_of(env):
    return next((os.path.join(p, 'cl.exe') for p in env.get('PATH', env.get('Path', '')).split(';') if os.path.exists(os.path.join(p, 'cl.exe'))), 'cl')


def one(src, out, env, binds, cl, puff):
    name = os.path.splitext(os.path.basename(src))[0]
    arg = []
    if name == 'binds_logic_test':
        if not binds:
            return name, 'SKIPPED', 'needs dlvr_binds.default.scr (--binds)'
        arg = [binds]
    d = os.path.join(out, name)
    os.makedirs(d, exist_ok=True)
    exe = os.path.join(d, name + '.exe')
    if os.path.exists(exe):
        os.remove(exe)   # our own output of the last run: a failed build must never run the old exe
    inc = [ROOT] + [os.path.join(ROOT, x) for x in ('ovr2xr', 'bootstrap', 'setup', 'launcher', 'common')] + [HERE, os.path.join(ROOT, 'third_party', 'puff')]
    cmd = ['cl', '/nologo', '/EHsc', '/W4', '/std:c++17'] + ['/I' + i for i in inc] + [
        src, puff, '/Fe:' + exe, '/Fo:' + d + '\\']
    with open(os.path.join(d, 'build.txt'), 'w') as f:
        if subprocess.run([cl] + cmd[1:], stdout=f, stderr=subprocess.STDOUT, env=env, cwd=d).returncode:
            return name, 'BUILD-FAILED', 'see ' + f.name
    with open(os.path.join(d, 'run.txt'), 'w') as f:
        rc = subprocess.run([exe] + arg, stdout=f, stderr=subprocess.STDOUT, env=env, cwd=HERE).returncode
    return name, 'PASS' if rc == 0 else 'FAIL', '' if rc == 0 else 'exit %d, see %s' % (rc, f.name)


def main():
    a = argparse.ArgumentParser()
    a.add_argument('--out', default=os.path.join(tempfile.gettempdir(), 'dlvr_tests'))
    a.add_argument('--jobs', type=int, default=max(2, (os.cpu_count() or 4) // 2))
    a.add_argument('--binds', default='')
    a.add_argument('--only', default='')
    a = a.parse_args()
    t0 = time.time()
    env = vc_env()
    src = [s for s in sorted(glob.glob(os.path.join(HERE, '*_test.cpp'))) if a.only in os.path.basename(s)]
    os.makedirs(a.out, exist_ok=True)
    cl, puff = cl_of(env), os.path.join(a.out, 'puff.obj')   # puff.c once, not once a test
    subprocess.run([cl, '/nologo', '/c', '/W4', os.path.join(ROOT, 'third_party', 'puff', 'puff.c'), '/Fo:' + puff], env=env, check=True, capture_output=True)
    with ThreadPoolExecutor(a.jobs) as ex:
        res = list(ex.map(lambda s: one(s, a.out, env, a.binds, cl, puff), src))
    n = {}
    for name, state, note in res:
        n[state] = n.get(state, 0) + 1
        if state != 'PASS':
            print('%-13s %s  - %s' % (state, name, note))
    print('%d tests: %s | %d jobs, %.0f s, output in %s' % (len(res), ', '.join('%d %s' % (v, k) for k, v in sorted(n.items())), a.jobs, time.time() - t0, a.out))
    sys.exit(n.get('FAIL', 0) + n.get('BUILD-FAILED', 0))


if __name__ == '__main__':
    main()
