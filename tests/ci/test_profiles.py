"""Test ownership and selection, independent of the frozen test framework."""
from pathlib import Path
import re
import sys

MODULE_DOMAINS = {
    'contract': 'contract', 'base': 'foundation', 'jobs': 'foundation',
    'platform': 'platform', 'io': 'io', 'codec': 'codec', 'dsp': 'dsp',
    'bank': 'bank', 'core': 'runtime', 'source': 'source', 'music': 'music',
    'api': 'api', 'physics': 'physics', 'livelink': 'livelink',
    'buildtool': 'buildtool', 'tests/selftest': 'testkit',
    'tests/embed': 'embed', 'tests/integration': 'integration',
}
DOMAINS = sorted(set(MODULE_DOMAINS.values()) | {'tool-model', 'tool-live', 'tool-ui'})
PROFILES = ('all', 'common', 'native', 'posix', 'symlink', 'device', 'alsa', 'locale')
LOCALE = {'buildtool_build_locale_posix_test', 'buildtool_json_locale_posix_test'}
POSIX = {'buildtool_build_edge_posix_test',
         'codec_runtime_has_no_encoder', 'tool_indep_s7_live_hang_test',
         'tool_indep_s7_live_hang_small', 'tool_indep_s7_live_Defect_ReplayOfAHugeBlockNumberDoesNotEnd'}
ALSA = {'platform_alsa_test', 'platform_indep_alsa_test'}
DEVICE = {'platform_device_play_test'}
SYMLINK = {'api_host_fs_symlink_test'}


def properties(test):
    return {p['name']: p['value'] for p in test.get('properties', [])}


def origin(test, graph, source):
    # A helper function's add_test lives in cmake/SonusModule.cmake, not its owner.
    # Walk outward until the module's CMakeLists.txt, not a name prefix (indep_* is ambiguous).
    node_id = test.get('backtrace')
    while node_id is not None:
        node = graph['nodes'][node_id]
        path = Path(graph['files'][node['file']])
        path = (source / path).resolve() if not path.is_absolute() else path.resolve()
        try:
            rel = path.relative_to(source).as_posix()
        except ValueError:
            rel = ''
        if rel == 'tool/test/CMakeLists.txt':
            return 'tool'
        for module in MODULE_DOMAINS:
            if rel == module + ('/CMakeLists.txt' if module.startswith('tests/') else '/test/CMakeLists.txt'):
                return module
        node_id = node.get('parent')
    raise ValueError(f"unclassified CTest owner: {test['name']}")


def domain(test, graph, source):
    owner = origin(test, graph, source)
    name = test['name']
    if owner != 'tool':
        return MODULE_DOMAINS[owner]
    if name.startswith(('tool_ui_', 'tool_app_', 'tool_indep_s7_ui_', 'tool_indep_app_')) or name in {
            'tool_indep_model_test', 'tool_indep_ui_test', 'tool_indep_concurrency_test'}:
        return 'tool-ui'
    if name.startswith(('tool_live_', 'tool_indep_s7_live_', 'tool_replay_', 'tool_profiler_')) or name == 'tool_indep_sync_test':
        return 'tool-live'
    return 'tool-model'


def capability(name):
    for tag, names in (('posix', POSIX), ('locale', LOCALE), ('alsa', ALSA), ('device', DEVICE), ('symlink', SYMLINK)):
        if name in names:
            return tag
    return 'common'


def native_platform(build):
    # CMAKE_SYSTEM_NAME is normally not cached. Read the generated system description.
    systems = list((build / 'CMakeFiles').glob('*/CMakeSystem.cmake'))
    if not systems:
        raise ValueError('CMakeSystem.cmake missing; configure the build first')
    values = set()
    for file in systems:
        text = file.read_text(encoding='utf-8')
        m = re.search(r'set\(CMAKE_SYSTEM_NAME "([^"]+)"\)', text)
        cross = re.search(r'set\(CMAKE_CROSSCOMPILING "?TRUE"?\)', text, re.I)
        if not m or cross:
            raise ValueError('cross-compiled or unknown test target; use a dedicated target runner')
        values.add(m.group(1))
    host = {'win32': 'Windows', 'linux': 'Linux', 'darwin': 'Darwin'}.get(sys.platform)
    if values != {host} or host is None:
        raise ValueError(f'configured target {values} differs from native runner {host}')
    return {'Windows': 'windows', 'Linux': 'linux', 'Darwin': 'macos'}[host]


def select(tests, graph, source, domains, profile, platform, omitted=None):
    allowed = {
        'all': {'common', 'posix', 'alsa', 'symlink', 'device', 'locale'},
        'common': {'common'}, 'native': {'common', 'posix', 'alsa'} if platform != 'windows' else {'common'},
        'posix': {'posix'}, 'locale': {'locale'}, 'alsa': {'alsa'}, 'symlink': {'symlink'}, 'device': {'device'},
    }[profile]
    if (profile in ('posix', 'locale') and platform == 'windows') or (profile == 'alsa' and platform != 'linux'):
        raise ValueError(f'{profile} is not supported on {platform}')
    meta = {t['name']: {'domain': domain(t, graph, source), 'capability': capability(t['name'])} for t in tests}
    for t in tests:
        # A fully stubbed Windows target can be assigned to the POSIX lane only
        # when both the configure exclusion record and skip property prove it.
        cmd = t.get('command', [])
        target = Path(cmd[0]).stem if cmd else t['name']
        if omitted and target in omitted and str(properties(t).get('SKIP_RETURN_CODE')) == '77':
            meta[t['name']]['capability'] = 'posix'
    chosen = {n for n, m in meta.items() if (not domains or m['domain'] in domains) and m['capability'] in allowed}
    if not chosen:
        raise ValueError('no tests selected; check configured features and domains')
    if domains:
        missing = set(domains) - {meta[n]['domain'] for n in chosen}
        if missing:
            raise ValueError(f'domains have no selected tests: {sorted(missing)}')
    # CTest auto-adds fixture setup/cleanup, but not ordinary DEPENDS. Close the
    # latter explicitly as well, and fail if a required test is not registered.
    by_name = {t['name']: t for t in tests}
    closure = set(chosen)
    while True:
        extra = set()
        for name in closure:
            p = properties(by_name[name])
            deps = p.get('DEPENDS', [])
            extra.update([deps] if isinstance(deps, str) else deps)
            fixtures = p.get('FIXTURES_REQUIRED', [])
            fixtures = {fixtures} if isinstance(fixtures, str) else set(fixtures)
            for t in tests:
                tp = properties(t)
                for k in ('FIXTURES_SETUP', 'FIXTURES_CLEANUP'):
                    v = tp.get(k, [])
                    if fixtures.intersection([v] if isinstance(v, str) else v):
                        extra.add(t['name'])
        if extra - by_name.keys():
            raise ValueError(f'unregistered test dependencies: {sorted(extra - by_name.keys())}')
        if extra <= closure:
            break
        closure.update(extra)
    # A selection never claims a capability that was explicitly excluded.
    if any(meta[n]['capability'] not in allowed for n in closure):
        raise ValueError('fixture/dependency crosses a forbidden capability boundary')
    return chosen, closure, meta


def read_omissions(path):
    """Existing configure scanner logs: retain partial-source omissions too."""
    out = {}
    if path is not None:
        for line in path.read_text(encoding='utf-8-sig').splitlines():
            m = re.match(r'^\s*--\s+([^:]+):\s+(.+)\s+\((.+)\)\s*$', line)
            if m:
                out.setdefault(m.group(1).strip(), []).append({'source': m.group(2), 'header': m.group(3)})
    return out
