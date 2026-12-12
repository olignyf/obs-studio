# Building and publishing releases

This fork uses the same GitHub Actions workflows as upstream OBS Studio. Use this page to produce downloadable builds and attach them to a GitHub Release on **your** fork (`olignyf/obs-studio`).

Official wiki (dev machine setup): [Install Instructions](https://github.com/obsproject/obs-studio/wiki/Install-Instructions)

## First sync with release branch

```powershell
git fetch upstream release/33.1
git fetch upstream --tags
git checkout -b release/33.1-x
git rebase upstream/release/33.1
git push --force-with-lease origin release/33.1-x
# Forks do not get tags automatically. CI needs them for CMake version
# (otherwise configure fails with VERSION "<hash>" format invalid).
git push origin --tags
```

## What CI already does

| Trigger | Workflow | Result |
| --- | --- | --- |
| Push to `master` or `release/**` | `.github/workflows/push.yaml` | Builds Windows / macOS / Ubuntu packages and uploads **Actions artifacts** |
| Push of a version tag | same | Same builds; official `obsproject` also signs Windows and opens a **draft** GitHub Release |
| Publishing that release | `.github/workflows/publish.yaml` | Flatpak / Steam / update channels (only on `obsproject`) |

Pushes that only change `*.md` files are ignored by CI (`paths-ignore` in `push.yaml`).

### Tag format (required for a real release)

Tags must match one of:

- `X.Y.Z` — stable (example: `33.0.1`)
- `X.Y.Z-betaN` or `X.Y.Z-rcN` — prerelease (example: `33.0.1-rc1`)

OBS also uses tags for `git describe` / CMake version. Fetch upstream tags into this clone, then **push them to your fork** so GitHub Actions can see them. A fork starts with **zero tags**; without them, CI fails in `versionconfig.cmake` with `VERSION "<hash>" format invalid`.

```powershell
git fetch upstream --tags
git push origin --tags
```

To push only a few tags instead of all of them:

```powershell
git push origin 33.1.0-rc1
git push origin 33.0.0
```

Empty commits and pushes that only change `*.md` files do **not** start the Push workflow. Touch a non-markdown file (for example `.github/ci-trigger.txt`) when you need to re-trigger CI.

## Publish from GitHub Actions (recommended)

On a **fork**, Windows code signing and the automatic draft-release job run only for `obsproject`. You still get packaged zip artifacts from CI; create the GitHub Release yourself.

### 1. Push the code you want to ship

Use a feature branch while developing. When you want a release build of that work, merge (or cherry-pick) onto a branch that CI packages — usually `master` — and push:

```powershell
git checkout master
git push origin master
```

Or push any branch that you will tag (the tag must point at the commit you want).

### 2. Prefer a `release/**` branch build — do not push a version tag to trigger CI

**Do not** push a version-like tag (`33.1.0-rc1`, `33.1.0-x-rc1`, `X.Y.Z`, …) just to start a build on the fork.

When the ref name looks like a version, macOS CI switches from a normal `xcodebuild build` to `archive` + `exportArchive`, which requires Apple `teamID` / signing secrets. On a fork those secrets are missing, so macOS fails with:

`exportArchive "teamID" should be non-empty`

even though the same commit built fine on `release/33.1-x`.

Also:

- Tags are **not** branch names. Keep shipping from `release/33.1-x` (or `master`). Do not invent a tag like `release/33.1.0-x-rc1`.
- `git push origin HEAD` does **not** push tags. Tags need `git push origin <tag>`.
- Empty commits / `*.md`-only pushes do not start the Push workflow (`paths-ignore`).

**Fork workflow that works:**

1. Push code on `release/33.1-x` (touch `.github/ci-trigger.txt` if needed).
2. Wait for the **branch** Push run; download Windows zips from Artifacts.
3. Create a GitHub Release in the UI (or with `gh`), create a **new** tag there targeting `release/33.1-x`, attach the zips, mark prerelease.

If you already pushed a version tag and macOS failed, you can still use the Windows artifacts from that run or from the earlier green branch run. You do not need a successful macOS job to publish a Windows zip.

### 3. Wait for the Push workflow

Open **Actions** on the fork and wait for the **branch** Push run to finish.

Windows artifacts look like:

- `obs-studio-windows-x64-<commitHash>`
- `obs-studio-windows-arm64-<commitHash>`

Each contains an unsigned zip such as `obs-studio-*-windows-x64.zip` (built with `cpack` via `.github/scripts/Package-Windows.ps1`).

### 4. Download artifacts and create a GitHub Release

With [GitHub CLI](https://cli.github.com/) authenticated to your fork:

```powershell
# From a clean download folder
gh run list --repo olignyf/obs-studio --branch 33.0.1-rc99 --limit 5
gh run download <RUN_ID> --repo olignyf/obs-studio

gh release create 33.0.1-rc99 `
  --repo olignyf/obs-studio `
  --title "OBS Studio 33.0.1-rc99 (fork)" `
  --notes "Unofficial fork build. Windows builds are unsigned." `
  --prerelease `
  .\obs-studio-windows-x64-*\*.zip `
  .\obs-studio-windows-arm64-*\*.zip
```

Or use the GitHub UI: **Releases → Draft a new release → choose the tag → upload the zip files**.

### Fork vs official differences

- **Unsigned Windows builds** on the fork (no Authenticode / no official installer pipeline).
- **No Flathub / Steam / Sparkle** publish steps (those require `obsproject` secrets).
- Artifacts expire on Actions after the retention period; attach them to a Release if you want them to stay available.

## Local Windows package (optional)

Use this when you want a zip without waiting for CI. You still need a full RelWithDebInfo build of the **whole** solution (including `libobs-d3d11`, `libobs-opengl`, `libobs-winrt`), not only the `obs-studio` frontend project.

```powershell
cd C:\dev\obs-studio.frank
git submodule update --init --recursive
git fetch upstream --tags

cmake --preset windows-x64
cmake --build --preset windows-x64 --config RelWithDebInfo
cmake --install build_x64 --prefix build_x64/install --config RelWithDebInfo

cd build_x64
cpack -C RelWithDebInfo
```

The package is written next to the build tree, for example:

`build_x64\obs-studio-*-windows-x64.zip`

Then publish:

```powershell
gh release create 33.0.1-rc99 `
  --repo olignyf/obs-studio `
  --title "OBS Studio 33.0.1-rc99 (fork)" `
  --notes "Unofficial local Windows build. Unsigned." `
  --prerelease `
  .\obs-studio-*-windows-x64.zip
```

### Debug tip

If OBS starts with **Failed to initialize video: Graphics module not found**, the RelWithDebInfo rundir is missing graphics DLLs. Build the full solution (or at least those three targets) for that config, then re-run `cpack`:

```powershell
cmake --build build_x64 --config RelWithDebInfo --target libobs-d3d11 libobs-opengl libobs-winrt
```

Confirm these exist before packaging:

`build_x64\rundir\RelWithDebInfo\bin\64bit\libobs-d3d11.dll`

## Suggested release checklist

1. Sync with upstream (fetch branch + tags).
2. Push upstream tags to the fork: `git push origin --tags` (needed for CMake version in CI).
3. Merge your feature branch into the commit you will ship.
4. Push `release/33.1-x` (non-markdown change if you need CI). Do **not** push a version tag just to build.
5. Confirm the **branch** Push workflow succeeded (macOS may still fail on a version-tag push; use the branch run).
6. Download Windows artifacts.
7. Create a GitHub Release on the fork (new tag targeting that branch) and attach the zips.
8. Mark prereleases clearly; do not present unsigned fork builds as official OBS.
