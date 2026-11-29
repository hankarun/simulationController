# Releases and file sync

The simulator software (the files under the install folder on each PC) is distributed as
**releases**. A release is a manifest: every file with its size and SHA-256. The orchestrator keeps
the manifests and file contents in a **release store**. Each PC compares its install folder with a
release, shows what differs, and copies or deletes files until it matches.

!!! info "Status"
    Done: the manifest format, the store, patches, local checking (`simrelease`).
    **Planned:** sync over the network. The agent will download from the orchestrator, the
    controller will show a filterable change list, and one action will sync all PCs. The design is
    described [below](#planned-sync).

## Concepts

| Term | Meaning |
|---|---|
| **Full release** | complete file list of a version, e.g. `2.4.0` |
| **Patch** | only the changed / new files and the deleted paths, on top of a `base` version |
| **Resolved manifest** | a patch applied to its base, recursively. Always a complete file list, and what a PC is compared against |
| **Group** | a label per file (default: top-level folder: `bin`, `data`, `shaders`, …) for filtering and patching parts of the product |
| **Keep** | glob patterns never compared, overwritten or deleted on the PCs (`logs/**`, `config/local/**`) |
| **Object** | a file's contents, stored once under its hash: identical files across versions take no extra space |

## Release store

On the orchestrator, normally `<data_dir>/releases`:

```text
releases/
├── 2.4.0/manifest.json        full
├── 2.4.1/manifest.json        patch, base 2.4.0
└── objects/
    ├── 9f/9f2c…e1             content of bin/visual.exe (2.4.0)
    └── 4a/4a77…0c             content of bin/visual.exe (2.4.1)
```

Format details: [Release manifest](reference/release-manifest.md).

## Workflow

```bash
# 1. Import a complete build as 2.4.0
simrelease create build/sim-2.4.0 --store data/releases --version 2.4.0 \
    --product sim --notes "Customer release" --keep 'logs/**' --keep 'config/local/**'

# 2. A hotfix: only the changed files in a folder with the same layout
simrelease patch hotfix/ --store data/releases --base 2.4.0 --version 2.4.1 \
    --delete bin/old_shader.dll --notes "Visual hotfix"

# 3. What does a PC need to go from its current files to 2.4.1?
simrelease check C:/Sim/current --store data/releases --version 2.4.1
#   update    18.0 MB  bin          bin/visual.exe
#   delete     1.2 MB  bin          bin/old_shader.dll
#   2 changes (2 total) against 2.4.1

# only one group / kind
simrelease check C:/Sim/current --store data/releases --version 2.4.1 --group shaders --kind update
```

### Patching a group of files

A patch can be limited to one part of the product, such as new shaders or a map pack. Put only
those files in the patch folder, and use `--group` rules to label them:

```bash
simrelease patch maps-2026-11/ --store data/releases --base 2.4.1 --version 2.4.2 \
    --group 'data/maps/**=maps'
```

Rules are `GLOB=NAME`. The first matching rule wins, and files that match none get their top-level
folder as group. Patches chain: 2.4.2 → 2.4.1 → 2.4.0. A PC always syncs against the resolved
complete list, so it does not matter which version it had before.

## How a PC is compared

1. **Scan** the install folder, hashing every file except `.simcontrol/` and the `keep` patterns.
   A hash cache in `<install>/.simcontrol/` remembers hashes by (size, modification time), so a
   re-check only hashes files that changed.
2. **Diff** against the resolved manifest:
    * `add`: in the release, not on the PC;
    * `update`: on both, hash differs;
    * `delete`: on the PC, not in the release.
3. The change list (path, kind, size, group) can be **filtered** before anything is applied.

Paths are validated: no absolute paths, no `..`, no backslashes, nothing inside `.simcontrol`.
A manifest can therefore never write outside the install folder.

## Planned: sync { #planned-sync }

```mermaid
sequenceDiagram
    participant C as controller
    participant O as orchestrator
    participant A as agent
    C->>O: check release 2.4.1 on all PCs
    O->>A: check_release {version, manifest}
    A->>A: scan + diff (hash cache)
    A-->>O: release_diff {changes}
    O-->>C: change list per PC (filter by path, group, kind)
    C->>O: sync selected changes
    O->>A: sync_release {changes}
    loop each file
        A->>O: GET /releases/objects/<sha256>
        A->>A: verify hash, write tmp, rename
    end
    A->>A: delete removed files, re-check
    A-->>O: sync_progress … done
```

* Files are downloaded by hash from the store, verified, written to a temporary name and renamed,
  so an interrupted sync leaves no half-written files.
* A PC with running apps refuses to sync: files of a running simulator are not replaced.
* After the sync the agent re-checks and records the installed version in `.simcontrol/`.
* Config: `[paths] releases_dir` on the orchestrator, `[release] install_dir` in `agent.toml`.
