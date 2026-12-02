---
name: release
description: Release a new version of oi-firmware (vX.Y.Z) - release branch, CHANGELOG, merge request into main, rebase of develop, documentation in oi-docs, tag and publication. Use when asked to release, bump or tag a version of the firmware.
argument-hint: vX.Y.Z
---

# Release oi-firmware

Flow: `release-vX.Y.Z` from `develop` → merge request into **`main`** → rebase `develop` on `main` → merge the oi-docs merge request of the release → tag `vX.Y.Z` on `main`. The tag pipeline publishes the binaries, the library and the documentation.

Never merge the release branch into `develop`, and never open a `develop` → `main` merge request.

## Rules

- Ask the user before every step that changes GitLab (push, merge request, merge, tag, force push), and show the result of each pipeline.
- No `@mention` in merge requests or comments unless the user asks.
- Merge only when the pipeline of the merge request is green.

## GitLab access

- Git over SSH: `git.openindus.com:31101`. Web and API: `https://gitlab.openindus.com` (`https://git.openindus.com` answers 502).
- glab: `glab auth status` must be ✓ for `git.openindus.com`. Otherwise the user runs in their own terminal (legacy personal access token, scope `api`):
  `glab auth login --hostname git.openindus.com --api-host gitlab.openindus.com --api-protocol https --git-protocol ssh`
- Project IDs: oi-firmware `218`, oi-docs `652`. Example: `glab api --hostname git.openindus.com projects/218/merge_requests/306`.
- glab is a snap: it cannot read `/tmp`. Pass merge request descriptions on standard input (`--description-file -`).
- `main/` is also a directory of the repository: write `refs/heads/main` or add `--` in git commands (`git log main --`).

## 1. Version

1. `git fetch origin --tags`, then list what goes into the release: `git log --oneline --no-merges origin/main..origin/develop`.
2. Read the last section of `CHANGELOG.md` (`# vX.Y.Z` of the version in `version.txt`, sometimes `# Unreleased`) and check that every `feat`/`fix` commit has an entry (user-visible effect, not the commit title).
3. Propose the number (breaking change or feature: minor at least; bugfixes only: patch). The user decides: it can differ from `version.txt` (e.g. v2.2.2 became v2.3.0).

## 2. Release branch

```bash
git switch develop && git pull --ff-only
git switch -c release-vX.Y.Z
printf 'vX.Y.Z' > version.txt     # no newline at the end
```

- `README.md`: badge `version-X.Y.Z-blue`.
- `components/openindus/idf_component.yml`: `version: "X.Y.Z"`.
- `CHANGELOG.md`: one `# vX.Y.Z` section with everything since the last tag (sections: Breaking changes, Features, Bugfixes, Documentation, Misc).
- `uv run tools/check_version.py` must print `OK`.
- Commit `chore: release vX.Y.Z`.

## 3. Merge request into main

1. Push `release-vX.Y.Z`, then `glab mr create --source-branch release-vX.Y.Z --target-branch main --title "vX.Y.Z: <summary>" --description-file - --push=false --yes` (summary of the CHANGELOG section).
2. Wait for the pipeline of the merge request (12 jobs, about 8 min): `projects/218/merge_requests/<iid>` → `head_pipeline`.
3. Merge: `glab api --method PUT projects/218/merge_requests/<iid>/merge -f sha=<full sha> -F should_remove_source_branch=true`.

## 4. Rebase develop on main

`develop` allows force push. Note its SHA before, and push with lease:

```bash
git fetch origin
git switch develop && git reset --hard origin/develop
git rebase origin/main
git push --force-with-lease=develop:<previous sha of origin/develop> origin develop
```

If `develop` received commits after the release branch, they stay on top of `main`: check `git log origin/main..develop`.

## 5. Documentation (oi-docs)

The documentation lives in oi-docs (`openindus/oi-soft/oi-docs`), see its README. Its CI builds the examples against the last release tag of the firmware, so a merge request documenting a new API fails until the tag exists.

- If an oi-docs merge request documents this release, mark it ready (`PUT projects/652/merge_requests/<iid>` with `title=` without `Draft:`), then merge it **just before the tag**. oi-docs does not require a green pipeline. The pipeline of `main` that follows fails on the examples, it is expected: nothing is published.
- Otherwise, nothing to do.

## 6. Tag

```bash
git fetch origin
git tag -a vX.Y.Z -m "Version X.Y.Z" origin/main
git push origin vX.Y.Z
```

The tag pipeline (14 jobs, about 8 min): 9 `build:bin:*`, `build:examples:library`, `deploy:bin` (36 binaries), `deploy:library`, then `trigger:docs`, which runs the oi-docs pipeline on `main` (about 6 min: `build:examples` against vX.Y.Z, then `deploy:docs`). Follow both: `projects/218/pipelines?ref=vX.Y.Z`, then `projects/218/pipelines/<id>/bridges` for the oi-docs pipeline.

## 7. Check online

- `https://openindus.com/oi-content/bin/oi-firmware-vX.Y.Z/core_firmware-vX.Y.Z.bin`: 200.
- `https://openindus.com/oi-content/doc/latest/index.html` and `.../doc/vX.Y.Z/index.html`: 200, `Last-Modified` of today. The version selector of `latest/` lists vX.Y.Z.

## 8. Next version

`check:version` now fails on every merge request into `develop`: `version.txt` equals the last tag. The first merge request after the release bumps it (patch by default, e.g. vX.Y.(Z+1)): `version.txt`, README badge, `idf_component.yml` and a new `# vX.Y.(Z+1)` section in `CHANGELOG.md`. Tell the user.
