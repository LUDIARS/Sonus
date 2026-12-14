#!/usr/bin/env node
// Regenerates .augur/tests.jsonl (Augur test ledger), .anatomia/layers.json and
// praesidium.json (Revisor native analysis settings) from
// the build itself, so the ledger never drifts from CMake / CTest.
//
//   node tools/augur/sync_ledger.mjs [--check] [--add <source> ...]
//
// 1. Configures build-augur-debug (the same directory tools/augur/run_test.cmake uses)
//    with the CMake file API, and reads every target's sources and dependencies.
// 2. Lists the tests with `ctest --show-only=json-v1`.
// 3. A test's business domains are the modules of every target in the link closure of
//    the executables it runs (plus build-system). Changing a module therefore selects
//    the tests of every module that links it (base -> everything, physics -> physics).
// 4. One ledger record per business domain runs all the tests of that domain in
//    parallel (the lists in .augur/domain-tests.json). Timing / load tests measure the
//    machine as much as the code, and the review host runs several domain blocks at
//    once, so they are not in the review ledger: .augur/timing-tests.json lists them for
//    a check on a quiet machine (cmake -DSND_TIMING=ON -P tools/augur/run_test.cmake).
//
// --check exits 1 when the files on disk differ from what would be written (for review).
// Existing records keep their createdAt / run statistics (matched by id).
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const REPOSITORY = 'LUDIARS/Sonus';
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const BIN = path.join(ROOT, 'build-augur-debug');
const LEDGER = path.join(ROOT, '.augur', 'tests.jsonl');
const LAYERS = path.join(ROOT, '.anatomia', 'layers.json');
const CREATED_AT = '2026-11-27T00:00:00.000Z';
const check = process.argv.includes('--check');

// Module (first path segment) -> business domain (spec/domains/<name>.domain.json).
const DOMAIN_OF = {
  base: 'base', platform: 'platform', jobs: 'jobs', io: 'io', codec: 'codec', dsp: 'dsp',
  bank: 'bank', core: 'core', source: 'source', music: 'music', api: 'api', physics: 'physics',
  livelink: 'livelink', buildtool: 'buildtool', tool: 'tool', contract: 'contract',
  tests: 'test-support', third_party: 'vendored-third-party', cmake: 'build-system', tools: 'build-system',
};
// Anatomia layers (.anatomia/layers.json). tool/ui and tool/app are the Tela screens.
const LAYER_OF_MODULE = {
  base: 'shared', contract: 'shared', tests: 'shared', third_party: 'shared', cmake: 'shared', tools: 'shared',
  platform: 'infrastructure', io: 'infrastructure', jobs: 'infrastructure',
  codec: 'domain-logic', dsp: 'domain-logic', bank: 'domain-logic', core: 'domain-logic', source: 'domain-logic',
  music: 'domain-logic', physics: 'domain-logic',
  api: 'application', livelink: 'application', buildtool: 'application', tool: 'application',
};
const layerOfDir = (dir) => {
  if (/^tool\/(ui|app)(\/|$)/.test(dir)) return 'presentation';
  return LAYER_OF_MODULE[dir.split('/')[0]] ?? 'shared';
};
// Tests whose assertions measure time or CPU load: checked by hand, not in review.
const TIMED = /(^|_)(load|bench|perf|cpu|budget)(_|$)|g1_scene|pipeline_bench|_timing/;

const posix = (p) => p.split(path.sep).join('/');
const rel = (p) => posix(path.relative(ROOT, path.resolve(ROOT, p)));
const norm = (p) => path.resolve(p).toLowerCase();
const run = (cmd, args) => execFileSync(cmd, args, { cwd: ROOT, encoding: 'utf8', maxBuffer: 1 << 28 });

// --- 1. configure with the file API -------------------------------------------------
const query = path.join(BIN, '.cmake', 'api', 'v1', 'query', 'codemodel-v2');
fs.mkdirSync(path.dirname(query), { recursive: true });
fs.writeFileSync(query, '');
const configure = ['-S', ROOT, '-B', BIN, '-DSND_BUILD_TESTS=ON', '-DSND_BUILD_TOOL_CORE=ON', '-DCMAKE_BUILD_TYPE=Debug'];
// Windows: CMake's default generator, the newest Visual Studio installed (as run_test.cmake;
// a fixed version fails on a host that has another one). -A only applies to Visual Studio.
const generator = process.env.CMAKE_GENERATOR ?? '';
if (process.platform === 'win32' && !fs.existsSync(path.join(BIN, 'CMakeCache.txt'))
    && (generator === '' || generator.startsWith('Visual Studio'))) {
  configure.push('-A', 'x64');
}
run('cmake', configure);

const reply = path.join(BIN, '.cmake', 'api', 'v1', 'reply');
const index = JSON.parse(fs.readFileSync(path.join(reply, fs.readdirSync(reply).filter((f) => f.startsWith('index-')).sort().pop()), 'utf8'));
const codemodel = JSON.parse(fs.readFileSync(path.join(reply, index.reply['codemodel-v2'].jsonFile), 'utf8'));
const config = codemodel.configurations.find((c) => c.name === 'Debug') ?? codemodel.configurations[0];
const targets = new Map();  // id -> { name, dir, deps, artifacts }
for (const t of config.targets) {
  const j = JSON.parse(fs.readFileSync(path.join(reply, t.jsonFile), 'utf8'));
  targets.set(j.id, {
    name: j.name,
    dir: posix(j.paths.source),
    deps: (j.dependencies ?? []).map((d) => d.id),
    artifacts: (j.artifacts ?? []).map((a) => norm(path.resolve(BIN, a.path))),
  });
}
const byArtifact = new Map();
for (const [id, t] of targets) for (const a of t.artifacts) byArtifact.set(a, id);
const closure = (id, seen = new Set()) => {
  if (seen.has(id)) return seen;
  seen.add(id);
  for (const d of targets.get(id)?.deps ?? []) closure(d, seen);
  return seen;
};
const moduleOf = (dir) => (dir === '.' || dir === '' ? 'cmake' : dir.split('/')[0]);

// --- 2. tests -------------------------------------------------------------------------
const ctest = JSON.parse(run('ctest', ['--test-dir', BIN, '-C', 'Debug', '--show-only=json-v1']));
const files = ctest.backtraceGraph?.files ?? [];
const nodes = ctest.backtraceGraph?.nodes ?? [];
const prop = (t, name) => (t.properties ?? []).find((p) => p.name === name)?.value;
// The commands come from the generated CTestTestfile.cmake files: ctest --show-only leaves
// them out until the executables exist. Multi-config generators write one add_test per
// configuration; the Debug one (or the only one) is kept.
const commandOf = new Map();
for (const f of fs.readdirSync(BIN, { recursive: true })) {
  if (path.basename(String(f)) !== 'CTestTestfile.cmake') continue;
  for (const line of fs.readFileSync(path.join(BIN, String(f)), 'utf8').split('\n')) {
    const m = /^\s*add_test\((.*)\)\s*$/.exec(line);
    if (!m) continue;
    const args = [...m[1].matchAll(/"((?:[^"\\]|\\.)*)"|\[=\[(.*?)\]=\]/g)].map((a) => a[1] ?? a[2]);
    const [name, ...command] = args;
    if (!name) continue;
    const debug = /\/Debug\//.test(command.join(' '));
    if (!commandOf.has(name) || debug) commandOf.set(name, command);
  }
}
const testTargets = (t) => {
  const ids = new Set();
  if (!t) return ids;
  for (const arg of commandOf.get(t.name) ?? []) {
    for (const part of String(arg).split(/[=;]/)) {
      const id = byArtifact.get(norm(part));
      if (id) ids.add(id);
    }
  }
  return ids;
};
const setupOf = new Map();  // fixture -> test names that set it up
for (const t of ctest.tests) for (const f of prop(t, 'FIXTURES_SETUP') ?? []) setupOf.set(f, [...(setupOf.get(f) ?? []), t.name]);
const testsByName = new Map(ctest.tests.map((t) => [t.name, t]));
const allModules = [...new Set([...targets.values()].map((t) => moduleOf(t.dir)))];

const old = new Map();
if (fs.existsSync(LEDGER)) {
  for (const line of fs.readFileSync(LEDGER, 'utf8').split('\n')) if (line.trim()) { const r = JSON.parse(line); old.set(r.id, r); }
}

// Per test: its business domains, program domain and the targets it runs.
const tests = [];
for (const t of ctest.tests) {
  if (prop(t, 'DISABLED')) continue;
  // The CMakeLists that registered the test: the first frame outside cmake/ (snd_add_test).
  let defFile;
  for (let n = nodes[t.backtrace]; n; n = n.parent !== undefined ? nodes[n.parent] : undefined) {
    const f = files[n.file];
    if (f && !rel(f).startsWith('cmake/')) { defFile = f; break; }
  }
  const defDir = defFile ? rel(path.dirname(defFile)) : '.';
  const ids = testTargets(t);
  for (const f of prop(t, 'FIXTURES_REQUIRED') ?? []) {
    for (const s of setupOf.get(f) ?? []) for (const id of testTargets(testsByName.get(s))) ids.add(id);
  }
  // Every module includes the contract headers (an INTERFACE target, absent from the
  // link dependencies), and every test is built by cmake/: both select every test.
  const modules = new Set([moduleOf(defDir), 'cmake', 'contract']);
  for (const id of ids) for (const c of closure(id)) modules.add(moduleOf(targets.get(c).dir));
  // A test that runs no target of this build (e.g. the embedding test configures its own
  // copy of the whole library) depends on every module.
  if (ids.size === 0 && /^tests\/embed/.test(defDir)) for (const m of allModules) modules.add(m);
  const business = [...new Set([...modules].map((m) => DOMAIN_OF[m]).filter(Boolean))].sort();
  const ownDir = ids.size > 0 ? targets.get([...ids][0]).dir : defDir;
  const program = [`${layerOfDir(ownDir)}:${ownDir}`];
  const targetNames = [...ids].map((id) => targets.get(id).name).sort();
  tests.push({ name: t.name, business, program: program[0], targetNames, timed: TIMED.test(t.name) });
}

// One record per business domain. Augur runs the records of a bundle one after another
// and Revisor gives each domain block 30 minutes, while the suite takes about an hour
// run serially (the longest test alone ten minutes in Debug). A domain's record runs
// all the tests that depend on it in parallel with ctest instead (run_test.cmake). The
// test lists live in .augur/domain-tests.json, so the command stays short. The timing
// tests are left out (see the top of this file) and listed in .augur/timing-tests.json.
const reviewed = tests.filter((t) => !t.timed);
const timedTests = tests.filter((t) => t.timed);
const domainTests = {};
for (const d of [...new Set(reviewed.flatMap((t) => t.business))].sort()) {
  const mine = reviewed.filter((t) => t.business.includes(d));
  domainTests[d] = {
    tests: mine.map((t) => t.name).sort(),
    targets: [...new Set(mine.flatMap((t) => t.targetNames))].sort(),
  };
}
const timingTests = {
  tests: timedTests.map((t) => t.name).sort(),
  targets: [...new Set(timedTests.flatMap((t) => t.targetNames))].sort(),
};
const records = Object.keys(domainTests).map((d) => {
  const name = `suite:${d}`;
  const file = 'tools/augur/run_test.cmake';
  const id = 't-' + createHash('sha1').update(`${REPOSITORY}\n${file}\n${name}`).digest('hex').slice(0, 12);
  const prev = old.get(id);
  const program = [...new Set(reviewed.filter((t) => t.business.includes(d)).map((t) => t.program))].sort();
  return {
    id, repository: REPOSITORY, name, file, runner: 'command',
    command: ['cmake', `-DSND_DOMAIN=${d}`, '-P', 'tools/augur/run_test.cmake'],
    kind: 'assurance',
    domains: { business: [d], program }, anchors: [],
    origin: { type: 'manual', ref: '', authoredBy: 'session' },
    runtime: true, always: false, status: prev?.status ?? 'active',
    createdAt: prev?.createdAt ?? CREATED_AT,
    ...(prev?.lastRunAt ? { lastRunAt: prev.lastRunAt } : {}),
    ...(prev?.lastFailedAt ? { lastFailedAt: prev.lastFailedAt } : {}),
    passStreak: prev?.passStreak ?? 0, runs: prev?.runs ?? 0,
  };
});
records.sort((a, b) => a.id.localeCompare(b.id));
const ledger = records.map((r) => JSON.stringify(r)).join('\n') + '\n';
const DOMAIN_TESTS = path.join(ROOT, '.augur', 'domain-tests.json');
const domainTestsText = JSON.stringify(domainTests, null, 1) + '\n';
const TIMING_TESTS = path.join(ROOT, '.augur', 'timing-tests.json');
const timingTestsText = JSON.stringify(timingTests, null, 1) + '\n';

// --- 3. layers: one `<dir>/*` glob per tracked directory (Anatomia: no overlap) -------
const dirs = new Set();
for (const f of run('git', ['ls-files']).split('\n').filter(Boolean)) {
  const d = path.posix.dirname(f);
  if (d !== '.' && !/^(spec|\.github|\.augur|\.anatomia)(\/|$)/.test(d)) dirs.add(d);
}
const layers = {
  $comment: 'Generated by tools/augur/sync_ledger.mjs. One `<dir>/*` glob per tracked directory; the layer follows the module (spec/domains).',
  layers: [...dirs].sort().map((d) => ({ glob: `${d}/*`, layer: layerOfDir(d) })),
  // Required by Anatomia: a missing value makes the whole analysis fail.
  mergeCouplingThreshold: 1,
  // Inner to outer: a layer may depend on itself and the layers before it.
  order: ['shared', 'infrastructure', 'domain-logic', 'application', 'presentation'],
};
const layersText = JSON.stringify(layers, null, 2) + '\n';

// --- 4. praesidium.json: every tracked translation unit with its compile settings ------
// Revisor's Praesidium analyses the changed C/C++ files (and headers through a unit that
// sees them) with these settings. They come from the same build, per source file.
const DEFINE_OK = /^[A-Za-z_][A-Za-z0-9_]*(?:=[A-Za-z0-9_]+)?$/;
const unitOf = new Map();
for (const t of config.targets) {
  const j = JSON.parse(fs.readFileSync(path.join(reply, t.jsonFile), 'utf8'));
  for (const src of j.sources ?? []) {
    if (src.compileGroupIndex === undefined) continue;
    const file = rel(src.path);
    if (file.startsWith('..') || file.startsWith('build-') || unitOf.has(file)) continue;
    const g = j.compileGroups[src.compileGroupIndex];
    if (!['C', 'CXX'].includes(g.language)) continue;
    const includes = [...new Set((g.includes ?? []).map((i) => rel(i.path)).filter((p) => !p.startsWith('..') && !p.startsWith('build-')))];
    const defines = [...new Set((g.defines ?? []).map((d) => d.define).filter((d) => DEFINE_OK.test(d)))].sort();
    const standard = g.language === 'C' ? 'c11' : 'c++20';
    unitOf.set(file, { file, standard, includes, ...(defines.length ? { defines } : {}) });
  }
}
// Sources this platform does not compile (POSIX-only tests on Windows, the other OS
// backends) take the settings of a compiled file in the same directory.
const compiled = new Set(unitOf.keys());
for (const f of run('git', ['ls-files']).split('\n').filter((x) => /\.(c|cc|cpp|cxx)$/.test(x))) {
  if (unitOf.has(f)) continue;
  const dir = path.posix.dirname(f);
  const sibling = [...unitOf.values()].find((u) => path.posix.dirname(u.file) === dir)
    ?? [...unitOf.values()].find((u) => u.file.startsWith(dir.split('/')[0] + '/'));
  if (sibling) unitOf.set(f, { ...sibling, file: f, standard: f.endsWith('.c') ? 'c11' : 'c++20' });
}
// Only the units praesidium.json already lists (plus `--add <file>`) are written: every
// new or changed unit is analysed by the PR that changes it, at most 256 per review, and
// most sources were never analysed. A PR that changes a source not listed yet adds it.
const PRAESIDIUM = path.join(ROOT, 'praesidium.json');
const existing = new Map(fs.existsSync(PRAESIDIUM)
  ? (JSON.parse(fs.readFileSync(PRAESIDIUM, 'utf8')).native ?? []).map((u) => [u.file, u]) : []);
const listed = new Set(existing.keys());
process.argv.forEach((a, i) => { if (a === '--add' && process.argv[i + 1]) listed.add(process.argv[i + 1]); });
// A source this build did not compile has only borrowed settings: an entry already in
// praesidium.json (written for the platform that compiles it) is kept as it is.
// An entry limited to some platforms (`platforms`, set by hand) keeps the limit; this
// build's settings replace it only when this host is one of those platforms.
const HOST = { win32: 'windows', linux: 'linux', darwin: 'macos' }[process.platform] ?? process.platform;
const unitFor = (f) => {
  const old = existing.get(f);
  if (old?.platforms) return compiled.has(f) && old.platforms.includes(HOST) ? { ...unitOf.get(f), platforms: old.platforms } : old;
  return compiled.has(f) ? unitOf.get(f) : old ?? unitOf.get(f);
};
const unknown = [...listed].filter((f) => unitFor(f) === undefined);
if (unknown.length > 0) console.warn(`praesidium.json: no compile settings for ${unknown.join(', ')} (dropped)`);
const praesidium = {
  version: 1,
  native: [...listed].map(unitFor).filter(Boolean).sort((a, b) => a.file.localeCompare(b.file)),
  web: [],
};
const praesidiumText = JSON.stringify(praesidium, null, 1) + '\n';

// Line endings are not content: a Windows checkout may hold CRLF (core.autocrlf).
const differs = (file, text) => !fs.existsSync(file) || fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n') !== text;
if (check) {
  const stale = [[LEDGER, ledger], [DOMAIN_TESTS, domainTestsText], [TIMING_TESTS, timingTestsText], [LAYERS, layersText], [PRAESIDIUM, praesidiumText]]
    .filter(([f, t]) => differs(f, t)).map(([f]) => rel(f));
  if (stale.length > 0) {
    console.error(`stale: ${stale.join(', ')} (run node tools/augur/sync_ledger.mjs)`);
    process.exit(1);
  }
} else {
  fs.mkdirSync(path.dirname(LEDGER), { recursive: true });
  fs.mkdirSync(path.dirname(LAYERS), { recursive: true });
  fs.writeFileSync(LEDGER, ledger);
  fs.writeFileSync(DOMAIN_TESTS, domainTestsText);
  fs.writeFileSync(TIMING_TESTS, timingTestsText);
  fs.writeFileSync(LAYERS, layersText);
  fs.writeFileSync(PRAESIDIUM, praesidiumText);
}
console.log(`${records.length} domain records (${reviewed.length} CTest tests; ${timingTests.tests.length} timing tests left to a manual check: ${timingTests.tests.join(', ')})`);
