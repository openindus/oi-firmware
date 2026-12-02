---
paths:
  - ".gitlab-ci.yml"
---

# GitLab CI

- Comments and messages in English.
- Pipelines run on merge requests into `main` or `develop`, and on tags. Every runner job has `tags: [oi-firmware]`, and `after_script` frees the runner (`rm -rf build managed_components`).
- Python scripts run with uv (`extends: .uv`, then `uv run tools/...`): the `espressif/idf` image does not have it.
- `check:version` fails as long as `version.txt` is not newer than the last tag: bump the version in the first merge request after a release.
- Publication (`deploy:*`) only on tags, over SSH with the protected `PROD_*` variables of the `oi-soft` group. `trigger:docs` runs the pipeline of oi-docs, which publishes the documentation.
- A change of the number of modules changes the count of binaries checked by `deploy:bin` (4 per module).
