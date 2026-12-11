# Task: Speed up the GitHub Actions pipeline (infrastructure-only)

## Outcome

Cut the wall-clock time of `.github/workflows/pr-checks.yml` from 10–15 min to roughly
3–4 min on warm caches while preserving every existing check, and repair three checks
that silently do nothing. Implement the changes below, verify them locally, then (only
with user approval) verify them in CI with a cold run and a warm re-run, and report
before/after timings.

Repository: `/home/jpste/Git/prismaticlauncher` (Ubuntu WSL; run commands with Bash).
GitHub repo: `ChicoState/prismaticlauncher` (public). Branch: `fix/github-actions-optimizing`.
`gh` is authenticated; use it for runs, logs, and caches (the GitHub MCP servers are not connected).

## Required reading and skills

Before changing files, read `AGENTS.md`, `documents/infrastructure_plan.md` (especially
§7 and §10), and these skills: `.agents/skills/infra-builder/SKILL.md`,
`.agents/skills/ci-cd-and-automation/SKILL.md`,
`.agents/skills/git-workflow-and-versioning/SKILL.md`, and
`.agents/skills/infra-planner/SKILL.md` (only for the wording of the §10 plan update).
Use `.agents/skills/code-review-and-quality/SKILL.md` for a self-review before handoff.
No delegation is needed; you are the single writer for every file below.

## Authorization and stop points

- Do not stage, commit, push, open/modify PRs, re-run workflows, or delete caches until
  the user explicitly approves. Ask once, after local verification passes, whether you
  may commit and push to `fix/github-actions-optimizing` for CI verification, and whether
  that approval also covers follow-up fix commits for this task.
- **Ask before touching line endings.** `git status` shows 36 modified files whose diffs
  are line-ending-only (CRLF in the working tree, LF in the index; confirm with
  `git diff --ignore-cr-at-eol --stat`, which should be empty). An ignored helper,
  `.agent-merge-line-endings.py`, indicates the CRLF state was restored deliberately.
  Four of these files must be edited by this task: `.github/workflows/pr-checks.yml`,
  `README.md`, `AGENTS.md`, `documents/infrastructure_plan.md`. Before editing them, ask the
  user to choose:
  (a) restore all 36 files to the index (`git checkout -- <files>`) and then edit with LF, or
  (b) leave the other 32 files untouched and save the four edited files with LF.
  Never change line endings of files you do not otherwise edit. New files use LF.
- If CodeQL turns out to be the slowest job by more than about 1 min, report the numbers
  and ask before moving it off pull requests (plan §7 requires it on PRs).
- If a technical assumption below proves wrong in CI, apply the smallest fix that
  preserves the intent and record the deviation in your report. Ask before any change
  outside the scope listed here.

## Measured baseline (from `gh`, last 6 successful runs)

| Job | Duration | Main costs |
|---|---|---|
| Windows native (`windows-2022`) | 9.5–15.1 min (critical path) | `vcpkg install` 6.5–10.6 min with 0 packages restored; OpenSSL alone 7.3 min, libarchive 2.1 min; build 1.3–2.3 min through serial MSBuild (Visual Studio generator, no `/m`); Qt step ~1 min even on cache hit because `install-qt-action` pip-installs aqtinstall (~50 s) before checking its cache |
| macOS native (`macos-15`) | 3.6–8.3 min | `vcpkg install` 2.4–3.2 min (mbedtls, libxml2, libiconv, libarchive from source); Qt 0.9–4.3 min (4.3 min on 2026-11-30 after 7-day cache eviction; Qt cache is 1.14 GiB) |
| Linux Docker | 1.6–2.1 min | Not on the critical path |
| Gitleaks | 5–16 s | Works; 0 findings |
| CodeQL | 4–10 s | No-op since 2026-10-19: its guard searches `prismatic-launcher/ui`, which no longer exists, so init/analyze are always skipped. Last real upload: 2026-09-21 |

Reference runs: `44833454003` (15 min Windows), `46498131194` (latest). The libarchive
default features `crypto` and `xar` cause the OpenSSL/mbedtls/libxml2/libiconv builds.
The app does not need them: `src/mods/ModInstaller.cpp` reads only zip/7z/rar/rar5 and
rejects encrypted entries with `archive_entry_is_encrypted`, which reads a header flag
and works without crypto. The tests write plain zip and 7z archives only.

## Changes to make

Keep the repository's existing style: tag-pinned actions (no SHA pinning), 2-space YAML,
and short comments only where a decision is not obvious (cache-key composition,
concurrency grouping, container retention). Keep job names unchanged.

### 1. Shared workflow values (`pr-checks.yml`)

Add a workflow-level `env` block so each value has one source of truth:

```yaml
env:
  QT_VERSION: '6.8.3'
  VCPKG_COMMIT: e0a6b8572cf0ac716fdc11466522cf744e97e0bd
  # Classic-mode packages for the native jobs; keep the libarchive features in sync with vcpkg.json.
  VCPKG_CI_PACKAGES: nlohmann-json libarchive[core,bzip2,lz4,lzma,zstd]
```

Use `${{ env.VCPKG_COMMIT }}` as the `ref:` of the pinned vcpkg checkout. The same
commit also appears in `vcpkg-configuration.json` and as `ARG VCPKG_COMMIT` in
`Dockerfile.ci`; leave those unchanged, and mention in a YAML comment that the values
must stay in sync.

### 2. Trim libarchive features (CI and `vcpkg.json`)

- CI: install `VCPKG_CI_PACKAGES` (above). In pwsh, never pass
  `libarchive[core,...]` unquoted, because PowerShell treats commas as array separators.
  Split the env string and splat it so each spec stays one argument:
  `$packages = $env:VCPKG_CI_PACKAGES -split '\s+' | Where-Object { $_ }` then
  `& "$vcpkg/vcpkg" install @packages --classic "--triplet=$triplet"`.
- `vcpkg.json`: replace the `"libarchive"` string with
  `{ "name": "libarchive", "default-features": false, "features": ["bzip2", "lz4", "lzma", "zstd"] }`,
  keeping `nlohmann-json` and `qtbase` as they are. This keeps local `dev-vcpkg` builds
  consistent with CI. The feature names are confirmed to exist at the pinned baseline
  (CI logs show `libarchive[bzip2,core,crypto,lz4,lzma,xar,zstd]`).
- Linux is unaffected: the Docker image uses Ubuntu's `libarchive-dev`.

### 3. vcpkg binary cache (native jobs)

Add a job-level env var
`VCPKG_BINARY_CACHE_DIR: ${{ github.workspace }}/build/vcpkg-binary-cache`. The `runner`
context is not available in job-level `env`, so use `github.workspace`.

Steps, in order, after both checkouts:

1. **Cache key inputs** (`shell: bash`, `id: cache-inputs`):
   ```bash
   # Runner image updates can change the compiler, which changes vcpkg package ABIs.
   echo "image=${ImageOS:-unknown}-${ImageVersion:-unknown}" >> "$GITHUB_OUTPUT"
   # Cache keys cannot contain commas, so reduce the package spec to a readable token.
   echo "packages=${VCPKG_CI_PACKAGES//[^A-Za-z0-9]/-}" >> "$GITHUB_OUTPUT"
   ```
2. **Restore** with `actions/cache/restore@v6` (`id: vcpkg-cache`):
   - `path: ${{ env.VCPKG_BINARY_CACHE_DIR }}`
   - `key: vcpkg-${{ runner.os }}-${{ runner.arch }}-${{ env.VCPKG_COMMIT }}-${{ steps.cache-inputs.outputs.packages }}-${{ steps.cache-inputs.outputs.image }}`
   - `restore-keys`: the same key without the image suffix (ending in `-`), then
     `vcpkg-${{ runner.os }}-${{ runner.arch }}-${{ env.VCPKG_COMMIT }}-`.

   Every input that changes which archives are needed must be in the primary key. An
   exact hit never re-saves, so a stale key would rebuild on every run without ever
   updating the cache. The restore-key fallback lets vcpkg reuse archives whose ABI
   did not change.
3. **Install dependencies** (existing pwsh step, modified):
   - `New-Item -ItemType Directory -Force -Path $env:VCPKG_BINARY_CACHE_DIR | Out-Null`
   - `$env:VCPKG_BINARY_SOURCES = "clear;files,$($env:VCPKG_BINARY_CACHE_DIR),readwrite"`
   - Keep the existing bootstrap, triplet selection, `$LASTEXITCODE` checks,
     `VCPKG_TARGET_TRIPLET` export, and the Windows `installed/<triplet>/bin` PATH entry.
4. **Prune stale archives** (`if: steps.vcpkg-cache.outputs.cache-hit != 'true'`, pwsh).
   This stops fallback restores from growing the cache without bound:
   ```powershell
   $statusFile = 'build/vcpkg/installed/vcpkg/status'
   $currentAbis = @(Select-String -Path $statusFile -Pattern '^Abi:\s*(\S+)' |
       ForEach-Object { $_.Matches[0].Groups[1].Value })
   if ($currentAbis.Count -eq 0) {
       Write-Warning 'No installed package ABIs found; skipping vcpkg cache pruning.'
       exit 0
   }
   Get-ChildItem -Path $env:VCPKG_BINARY_CACHE_DIR -Recurse -File -Filter '*.zip' |
       Where-Object { $currentAbis -notcontains $_.BaseName } |
       Remove-Item -Force
   ```
   On the first CI run, confirm in the log or by listing the directory that archives
   are named `<abi>.zip`. If the layout differs, remove this step and report it.
5. **Save** with `actions/cache/save@v6`
   (`if: steps.vcpkg-cache.outputs.cache-hit != 'true'`,
   `key: ${{ steps.vcpkg-cache.outputs.cache-primary-key }}`). Save immediately after
   the install, not in a post step, so the cache is kept even if the build or tests
   fail later. A "unable to reserve cache" warning from a concurrent run is acceptable.

### 4. Qt install with its own cache (native jobs)

Replace the `install-qt-action` step (`cache: true`) with:

1. `actions/cache/restore@v6`, `id: qt-cache`, `path: ${{ runner.workspace }}/Qt`,
   `key: qt-${{ runner.os }}-${{ runner.arch }}-${{ env.QT_VERSION }}-qtbase-v1`.
2. `jurplel/install-qt-action@v4` only when `steps.qt-cache.outputs.cache-hit != 'true'`,
   with `version: ${{ env.QT_VERSION }}`, `archives: qtbase`, `cache: false`. CMake uses
   only Core, Network, Test, and Widgets, all of which are in qtbase.
3. `actions/cache/save@v6` under the same condition, using the restore step's
   `cache-primary-key`.
4. An **Export Qt environment** step that always runs (pwsh), so hits and misses
   produce the same environment. It recreates what `install-qt-action` sets (from logs:
   PATH prepended with `<root>/bin`, `QT_ROOT_DIR`, `QT_PLUGIN_PATH`, `QML2_IMPORT_PATH`).
   The root is the single directory under `$env:RUNNER_WORKSPACE/Qt/$env:QT_VERSION`
   (`msvc2022_64` on Windows, `macos` on macOS). Fail with a clear message if
   `<root>/lib/cmake/Qt6/Qt6Config.cmake` is missing. Write `QT_ROOT_DIR`,
   `QT_PLUGIN_PATH`, `QML2_IMPORT_PATH`, and `CMAKE_PREFIX_PATH=<root>` to
   `$env:GITHUB_ENV`, and `<root>/bin` to `$env:GITHUB_PATH`. Windows also needs the bin
   directory on PATH so the tests find the Qt DLLs.

The old `install-qt-action-*` caches (1.14 GiB macOS, 325 MiB Windows) will expire
without use; do not delete them.

### 5. Windows on Ninja

- Remove the `Configure CMake (Visual Studio)` step and the `runner.os != 'Windows'`
  condition. Use one `Configure CMake` step for both OSes with the preset's Ninja
  generator and the existing toolchain, `VCPKG_MANIFEST_MODE=OFF`, and
  `VCPKG_TARGET_TRIPLET` arguments.
- Add a Windows-only step after `ilammy/msvc-dev-cmd@v1` that writes `CXX=cl` to
  `$env:GITHUB_ENV`. Otherwise CMake may pick another compiler from the runner PATH;
  the Qt kit is MSVC 2022.
- Build with `cmake --build --preset dev` and test with
  `ctest --preset dev --output-on-failure`; `--config Debug` and `-C Debug` are
  unnecessary with a single-config generator.
- Add a short `Show build toolchain` step (`cmake --version`, `ninja --version`).
  The developer environment set by msvc-dev-cmd should put Visual Studio's bundled
  Ninja on PATH. If it doesn't, install Ninja with the smallest reliable step and report it.
- `ilammy/msvc-dev-cmd@v1` emits a Node.js 20 deprecation warning and has no newer
  release; keep it and note the warning in the report.

### 6. Triggers, concurrency, path filters, schedule (`pr-checks.yml`)

- Add the same `paths-ignore` list under both `pull_request` and `push` (main):
  `'**.md'`, `'documents/**'`, `'.agents/**'`, `'.claude/**'`, `'.codex/**'`,
  `'.github/agents/**'`, `'.vscode/**'`, `'LICENSE'`. No Markdown is compiled into the app
  (no `.md` in `resources.qrc`). This is safe because the org ruleset on `main` requires
  reviews but no status checks. Note in the report that a `changes` job is needed
  instead if required checks are added later.
- Add `schedule: - cron: '23 8 * * 1,4'` (Mon/Thu). Restores reset the 7-day cache
  eviction clock, keep main-scoped caches warm for PRs, and provide the scheduled
  CodeQL run from plan §7. Scheduled runs start only after this file is on `main`.
- Add:
  ```yaml
  concurrency:
    # Cancel superseded runs of the same PR; main pushes and scheduled runs get unique groups.
    group: ${{ github.workflow }}-${{ github.event_name == 'pull_request' && format('pr-{0}', github.event.pull_request.number) || github.run_id }}
    cancel-in-progress: true
  ```

### 7. Move Gitleaks to `.github/workflows/secret-scan.yml`

- Create it with `name: Secret scan`, triggers `pull_request` and `push` to `main` with
  **no** path filters (docs can contain secrets), `permissions: contents: read`, the
  same concurrency pattern, and a `secrets` job named `Secret scan` on `ubuntu-24.04` with
  `timeout-minutes: 10`.
- Its steps: `actions/checkout@v7` with `fetch-depth: 0`, then `gitleaks/gitleaks-action@v3`
  (v3 only changes the runtime from Node 20 to Node 24) with the same
  `GITHUB_TOKEN`/`GITLEAKS_LICENSE` env.
- Remove the `secrets` job from `pr-checks.yml`.
- Add `.github/workflows/secret-scan.yml` to `required_files` in
  `scripts/verify-infrastructure.sh` (this file is LF via `.gitattributes`).

### 8. Repair CodeQL (`pr-checks.yml`)

- Delete the obsolete `Check for C/C++ source` step and its `if:` conditions.
- Use `actions/checkout@v7` and `github/codeql-action/init@v4` with `languages: c-cpp`,
  `build-mode: none`, `queries: security-and-quality` (plan §7).
- Use `github/codeql-action/analyze@v4` with `category: /language:c-cpp`.
- Keep `permissions: contents: read, security-events: write`; add `timeout-minutes: 30`.
- Record CodeQL's duration. If pull requests come from forks, check whether the SARIF
  upload fails there (fork tokens are read-only) and report it.

### 9. Linux diagnostics that actually upload (`quality` job)

Currently `build/` and `coverage/` exist only inside the `--rm` container, so the
failure artifact is always empty. Instead:

- Run validation as `docker run --name prismatic-linux-validation prismaticlauncher-ci:ci`
  (no `--rm`).
- Add a `Collect diagnostics` step (`if: failure()`) that runs `mkdir -p diagnostics`, then
  `docker cp` of `/workspace/coverage`, `/workspace/build/coverage/Testing`, and
  `/workspace/build/coverage/CMakeFiles/CMakeConfigureLog.yaml` into `diagnostics/`,
  each with `|| true`.
- Upload `diagnostics/` with `actions/upload-artifact@v7` (`if: failure()`,
  `if-no-files-found: ignore`).
- Add a final step with `if: always()` that runs
  `docker rm --force prismatic-linux-validation || true`.

Leave the image build, the infrastructure smoke-test step, and the commented-out
format/static-analysis lines unchanged.

### 10. Housekeeping

- Set `timeout-minutes`: `quality` 20, `native-build` 45, `codeql` 30 (secret scan 10, above).
- Use `actions/checkout@v7` everywhere in `pr-checks.yml`.
- On native-job failure, upload `build/dev/Testing/Temporary/` with
  `actions/upload-artifact@v7` (artifact name includes `matrix.os`,
  `if-no-files-found: ignore`). Plan §10 asks for CTest logs on failure.

### 11. Documentation

- `README.md`, "CI and releases": replace the two duplicated, partly inaccurate opening
  paragraphs with one accurate description. Cover:
  - which jobs run;
  - Qt 6.8.3 `qtbase` and the vcpkg classic-mode packages with their libarchive features;
  - Ninja with MSVC on Windows;
  - the Qt and vcpkg binary caches and how their keys are composed;
  - `secret-scan.yml`;
  - docs-only changes skipping build jobs;
  - the twice-weekly schedule;
  - superseded-run cancellation;
  - that formatting and static analysis are currently disabled in CI.

  Keep the `VS Code custom agents` heading unchanged, because
  `scripts/sync-vscode-agents.py` links to `README.md#vs-code-custom-agents`.
- `documents/infrastructure_plan.md` §10A: make minimal factual updates for the
  workflow files (`secret-scan.yml`), the triggers (path filters, schedule, concurrency),
  and the caching now implemented. Do not change any technology decision.
- `AGENTS.md` repository map: list `.github/workflows/secret-scan.yml` alongside the
  existing workflows.
- Then run `python3 scripts/sync-vscode-agents.py --check`.

## Out of scope (do not change)

- `Dockerfile.ci`, including the unused vcpkg clone.
- `CMakeLists.txt`, `CMakePresets.json`, `src/`, `tests/`, `release.yml`.
- Re-enabling formatting or static analysis. 16 of 60 C++ files currently fail
  clang-format, and `scripts/static-analysis.sh` points at stale `prismatic-launcher/src`
  paths. Leave this for a follow-up PR.
- Parallel CTest, Docker layer caching, SHA-pinning actions.
- Changing the Linux Qt version (Ubuntu's 6.4.2) or adding sanitizers or fuzzing.
- Unrelated stale docs. List them in the report instead.

## Verification

### Local (before asking to push)

1. Parse both workflows: `python3 -c "import yaml,sys; [yaml.safe_load(open(f)) for f in sys.argv[1:]]" .github/workflows/pr-checks.yml .github/workflows/secret-scan.yml`.
2. Lint the workflows with actionlint through Docker, using a pinned tag, for example
   `docker run --rm -v "$PWD:/repo" -w /repo rhysd/actionlint:1.7.12`. Confirm the tag
   exists first; actionlint is not installed locally. Fix every finding in files you changed.
3. Rebuild the Linux image and run the Linux checks:
   `docker build --pull=false -f Dockerfile.ci -t prismaticlauncher-ci:local .`, then
   `docker run --rm --entrypoint bash prismaticlauncher-ci:local -lc ./scripts/verify-infrastructure.sh`.
4. Exercise the diagnostics commands against the local image:
   - run `docker run --name prismatic-linux-validation prismaticlauncher-ci:local`;
   - run the same `docker cp` commands into a temp directory and confirm the files exist;
   - remove the container, then `docker image rm prismaticlauncher-ci:local`.
5. Run `python3 scripts/sync-vscode-agents.py --check`, `git diff --check`, and
   `git diff --ignore-cr-at-eol --stat`.
6. Read every changed file as a maintainer. Check that the diffs contain only intended
   lines and use the line endings agreed with the user.
7. vcpkg is not installed locally (`VCPKG_ROOT` is unset). Do not install it; the
   feature trim is verified in CI.

### CI (only after the user approves committing and pushing)

1. Cold run: all jobs green.
   - Windows and macOS vcpkg plans show no `openssl`, `mbedtls`, `libxml2`, or `libiconv`
     and still include `zlib`.
   - Windows configure reports an MSVC compiler with Ninja (`[n/N]` build lines).
   - The Qt install ran with `archives: qtbase`, and the cache save steps ran.
   - `gh cache list --repo ChicoState/prismaticlauncher` shows new `qt-*` and `vcpkg-*` keys.
   - CodeQL ran init and analyze, and
     `gh api repos/ChicoState/prismaticlauncher/code-scanning/analyses` shows a new c-cpp analysis.
   - `secret-scan.yml` ran.
   - The same test suites pass on Linux, Windows, and macOS as in the baseline (Linux: 11 suites).
2. Warm run: re-run the whole workflow with `gh run rerun <run-id>`.
   - The Qt install step is skipped.
   - vcpkg reports `Restored N package(s)` and builds nothing.
   - The save and prune steps are skipped.
3. Measure each run with this script:
   ```bash
   gh run view <RUN_ID> --repo ChicoState/prismaticlauncher --json jobs --jq '.jobs[] | .name as $job | .steps[] | [$job, .name, .conclusion, .startedAt, .completedAt] | @tsv' |
   while IFS=$'\t' read -r job step conclusion started completed; do
     seconds=$(( $(date -d "$completed" +%s) - $(date -d "$started" +%s) ))
     printf '%-40.40s | %-45.45s %-8s %4dm%02ds\n' "$job" "$step" "$conclusion" $((seconds / 60)) $((seconds % 60))
   done
   ```
   The targets are estimates, not guarantees: warm Windows about 3 min, macOS about
   2 min, Linux about 2 min, total wait about 3–4 min. Cold, after a compiler or vcpkg
   change, Windows should be about 5–6 min. If you miss them, use step timings to
   explain why before proposing further changes.
4. Verify the docs-only skip and concurrency cancellation by reviewing the
   configuration. Test them live only if the user approves an extra commit.

## Report

Return:

- the changed files and a one-line summary of each change;
- the local verification commands with their results;
- a before/after table per job (cold and warm) with run IDs;
- any deviations from these instructions and why;
- what was not verified;
- open items:
  - the CodeQL duration decision, if needed;
  - fork-PR upload behaviour;
  - the msvc-dev-cmd Node 20 warning;
  - a follow-up PR to re-enable formatting and static analysis;
  - the missing encrypted-archive test (the README claims rejection, but no test covers it);
  - stale docs found.
