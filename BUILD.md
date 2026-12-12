# Building and publishing releases

This fork uses the same GitHub Actions workflows as upstream OBS Studio. Use this page to produce downloadable builds and attach them to a GitHub Release on **your** fork (`olignyf/obs-studio`).

Official wiki (dev machine setup): [Install Instructions](https://github.com/obsproject/obs-studio/wiki/Install-Instructions)

## First sync with release branch

git fetch upstream release/33.1
git checkout -b release/33.1-x
git rebase upstream/release/33.1
git push --force-with-lease origin release/33.1-x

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

OBS also uses tags for `git describe` / CMake version. Fetch upstream tags into this clone before tagging if you do not have them yet:

```powershell
git fetch upstream --tags
```

## Publish from GitHub Actions (recommended)

On a **fork**, Windows code signing and the automatic draft-release job run only for `obsproject`. You still get packaged zip artifacts from CI; create the GitHub Release yourself.

### 1. Push the code you want to ship

Use a feature branch while developing. When you want a release build of that work, merge (or cherry-pick) onto a branch that CI packages — usually `master` — and push:

```powershell
git checkout master
git push origin master
```

Or push any branch that you will tag (the tag must point at the commit you want).

### 2. Create and push a version tag

```powershell
git tag -a 33.0.1-frank.1 -m "OBS Studio 33.0.1-frank.1"
git push origin 33.0.1-frank.1
```

Use a tag that still matches the version regex above if you want CI’s release renaming logic to treat it as a release candidate / beta. A custom suffix like `-frank.1` is fine for humans, but the workflow’s “valid tag” check only accepts `X.Y.Z`, `X.Y.Z-betaN`, and `X.Y.Z-rcN`. Prefer one of those forms for fork releases as well:

```powershell
git tag -a 33.0.1-rc99 -m "Fork build 33.0.1-rc99"
git push origin 33.0.1-rc99
```

### 3. Wait for the Push workflow

Open **Actions** on the fork and wait for the **Push** run for that tag / commit to finish.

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

1. Sync `master` with upstream (and fetch tags).
2. Merge your feature branch into the commit you will tag.
3. Push the branch, then push a valid version tag.
4. Confirm the **Push** workflow succeeded.
5. Download Windows (and any other) artifacts.
6. Create a GitHub Release on the fork and attach the zips.
7. Mark prereleases clearly; do not present unsigned fork builds as official OBS.
