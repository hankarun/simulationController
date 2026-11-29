# Release manifest

Format `simcontrol-release/1`, UTF-8 JSON, written with one file per line so manifests diff well
in version control.

```json
{
  "format":  "simcontrol-release/1",
  "product": "sim",
  "version": "2.4.1",
  "kind":    "patch",
  "base":    "2.4.0",
  "created": "2026-11-28T10:15:00Z",
  "notes":   "Visual hotfix",
  "keep":    ["logs/**", "config/local/**"],
  "files": [
    {"path": "bin/visual.exe", "size": 18874368, "sha256": "9f2c…", "group": "bin"}
  ],
  "delete": ["bin/old_shader.dll"]
}
```

| Field | Type | |
|---|---|---|
| `format` | string | must be `simcontrol-release/1` |
| `product` | string | product name; a patch inherits it from its base if empty |
| `version` | string | letters, digits, `.` `-` `_` `+`; used as the store folder name |
| `kind` | `"full"` / `"patch"` | |
| `base` | string | patch only: the version it applies to (full or patch) |
| `created` | string | ISO 8601 UTC |
| `notes` | string | free text |
| `keep` | string[] | globs never synced on PCs; a patch with an empty list inherits the base's |
| `files` | object[] | sorted by `path` |
| `files[].path` | string | relative to the install folder, `/` separators |
| `files[].size` | integer | bytes |
| `files[].sha256` | string | 64 lowercase hex digits |
| `files[].group` | string | filter / patch label |
| `delete` | string[] | patch only: paths removed from the base |

## Globs

| Pattern | Matches |
|---|---|
| `*` | any characters except `/` |
| `**` | any characters including `/` (any depth) |
| `?` | one character except `/` |

`logs/**` matches everything below `logs/`; `*.tmp` only top-level `.tmp` files; `**/*.tmp` all.

## Path rules

A path is refused if it is empty, absolute (`/x`, `C:/x`), contains `\`, an empty segment (`a//b`),
`.` or `..`, or starts with `.simcontrol`.

## Resolving a patch

```text
resolved(v) = v                                   if v.kind == full
resolved(v) = apply(resolved(v.base), v)          if v.kind == patch

apply(base, patch):
    files = base.files − patch.delete, then patch.files replace / add by path
    keep  = patch.keep or base.keep
```

## Store layout

```text
<store>/<version>/manifest.json
<store>/objects/<sha256[0:2]>/<sha256>
```

Objects are immutable and shared by all versions. Importing a file that already exists in the
store only adds a manifest entry.
