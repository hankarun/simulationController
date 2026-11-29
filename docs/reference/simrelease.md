# simrelease CLI

Creates and inspects releases in a release store. It runs on the build machine or the
orchestrator.

```text
simrelease <command> [options]
```

All commands take `--store <dir>` (the release store, normally `<orchestrator data_dir>/releases`).
Exit code 0 on success, 1 on an error (printed as `error: …`).

## create

Import a complete folder as a full release.

```bash
simrelease create <dir> --store <store> --version <v> [--product sim] [--notes "…"] \
    [--keep GLOB]... [--group GLOB=NAME]...
```

| Option | |
|---|---|
| `<dir>` | folder with the complete product files |
| `--version` | new version; fails if it exists |
| `--product` | product name (default `sim`) |
| `--notes` | release notes |
| `--keep` | glob never synced on PCs (repeatable) |
| `--group` | `GLOB=NAME` group rule, first match wins (default: top-level folder) |

## patch

Import changed / new files on top of an existing release.

```bash
simrelease patch <dir> --store <store> --base <v> --version <new> \
    [--delete PATH]... [--notes "…"] [--group GLOB=NAME]...
```

| Option | |
|---|---|
| `<dir>` | folder with only the new / changed files, same layout as the install |
| `--base` | version the patch applies to |
| `--delete` | path to remove (repeatable) |

## list

```bash
simrelease list --store <store>
# 2.4.1    patch  on 2.4.0        3 files     18.4 MB  2026-11-28T10:15:00Z  Visual hotfix
# 2.4.0    full                1204 files      6.1 GB  2026-11-20T08:00:00Z  Customer release
```

Newest first. For a patch, the file count and size are those of the patch itself.

## show

```bash
simrelease show <version> --store <store> [--resolved]
```

Prints the stored manifest. With `--resolved`, it prints the complete file list after the patch
chain is applied.

## check

```bash
simrelease check <install-dir> --store <store> --version <v> [--group NAME] [--kind add|update|delete]
```

Scans the install folder and lists what must change to match the resolved release:

```text
update     18.0 MB  bin          bin/visual.exe
add         2.1 MB  shaders      shaders/water.bin
delete      1.2 MB  bin          bin/old_shader.dll
3 changes (3 total) against 2.4.1
```

Unreadable files are reported as `warning:` on stderr. `check` changes nothing.
