# CI runner

The Linux jobs in `.github/workflows/build.yml` (build and test, Flatpak,
release) run on a self-hosted GitHub Actions runner on a maintainer's machine, because the
repository's GitHub-hosted minutes ran out. Windows and macOS builds are paused
for now; when they return they should use GitHub-hosted runners for `main`
and `v*` tags only.

## The runner

- Lives in `~/actions-runner` (not in a repo checkout), registered to
  `evepetal/GoBlocks` as `runner-1` with labels `self-hosted, Linux, X64,
  goblocks-linux`.
- Runs as the user, not root, through the systemd user unit
  `~/.config/systemd/user/github-actions-runner.service`. It starts at login
  and stops at logout, so CI waits in the queue while nobody is logged in.
- A second runner, `runner-2`, lives in `~/actions-runner-2` with its own
  unit `github-actions-runner-2.service`, so two PRs build side by side. Each
  build is limited to 6 parallel jobs (`CMAKE_BUILD_PARALLEL_LEVEL`) so the
  two share the machine's threads.
- Builds run at low CPU and I/O priority so the desktop stays responsive.

## Caches

Each runner keeps its Debug build tree in
`~/.cache/goblocks-ci/<runner name>/build-debug` (the workspace's `build` is a
link to it), so Ninja rebuilds only what changed and the pinned libraries are
not downloaded again. Compiles also go through `ccache` (shared by both
runners) when it is installed. The Flatpak job keeps its flatpak-builder state
in the same per-runner folder, including its own compiler cache
(`--ccache`), so the pinned libraries are compiled once, not every nightly.

So on the runner a pull request or nightly rarely compiles SDL, Luau, Jolt,
Manifold or Dear ImGui again; prebuilt bundles (below) are for fresh build
trees, such as cloud containers. The Flatpak never uses a bundle, so
`--ccache` is what saves it that work. If a cached tree ever gets into a bad state,
delete `~/.cache/goblocks-ci` and the next run starts fresh.

Pull requests and pushes that only change Markdown files or `docs/` skip the
build.

Pushes to `main` also run "Publish prebuilt dependencies": it builds the
compiled-library bundle that matches the CI build (`deps/README.md`) and
adds it to the `deps` release, but only when the release does not have it
yet, so normally it finishes in seconds. The Configure step passes the job's
token to CMake so it can download that bundle; with the build tree kept
between runs it rarely needs to. The same job also builds the Ubuntu 24.04
bundles that cloud containers use, inside an Ubuntu container
(`deps/build-ubuntu-bundles.sh`), whenever the dependency files or the
Ubuntu image changed since the last time (a marker file on the release
records both).

Podman is optional. Without it that step only prints a warning and CI
stays green; what is lost is that cloud threads compile the pinned
libraries themselves, about two extra minutes per fresh build. The CI
build itself does not need podman. Podman
runs containers without root, but needs the runner's user to own a range of
sub-user ids. If `podman run --rm docker.io/library/ubuntu:24.04 true`
complains about them, add a range once:
`sudo usermod --add-subuids 100000-165535 --add-subgids 100000-165535 $USER`.

Useful commands:

```bash
systemctl --user status github-actions-runner
journalctl --user -u github-actions-runner -f
systemctl --user restart github-actions-runner
# the second runner: same commands with github-actions-runner-2
```

## Packages the jobs expect

Jobs cannot use sudo, so the build tools are installed on the machine (Arch Linux):

```bash
sudo pacman -S --needed cmake ninja gcc python glslang vulkan-swrast \
  libx11 libxext libxrandr libxcursor libxi libxss libxtst libxkbcommon \
  wayland wayland-protocols mesa libdrm libpulse dbus systemd-libs \
  flatpak flatpak-builder ccache mold podman
```

CI links with mold (`GOBLOCKS_USE_MOLD`); without it the build still
works, with a warning, using the default linker.

The Flatpak job uses a per-user Flatpak install and pulls the
`org.freedesktop.Sdk//25.08` runtime from Flathub if it is missing. When a
change needs a new system package, add it here and install it on the runner
before the PR's CI can pass.

## Re-registering

If the runner is removed from the repository settings, register it again with
a token from the GitHub CLI:

```bash
cd ~/actions-runner
./config.sh --url https://github.com/evepetal/GoBlocks --name runner-1 \
  --labels goblocks-linux --replace \
  --token "$(gh api -X POST repos/evepetal/GoBlocks/actions/runners/registration-token --jq .token)"
```

## Public repository safety

Pull requests from forks never run on these runners (see `fork-checks` and the
`if:` on `test` in `.github/workflows/build.yml`); they get light checks on a
GitHub-hosted runner. Also set these in the repository's Settings, which a
workflow file cannot do:

- Actions > General > Fork pull request workflows: require approval for all
  outside collaborators.
- Actions > General > Workflow permissions: read repository contents only.
- Never add a `pull_request_target` workflow that checks out the pull
  request's code.
- Keep the self-hosted runners for this repository only, not an organisation.
