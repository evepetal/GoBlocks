# Continuous integration

All CI jobs run on GitHub-hosted runners (`ubuntu-24.04`). The repository has
no self-hosted runner, so nothing a pull request contains ever runs on a
maintainer's own machine.

## Workflows

- `.github/workflows/build.yml`
  - **Build and test**: module checks, then a Debug build with the address
    and undefined-behaviour sanitizers, then every test (Mesa's software
    Vulkan driver, lavapipe, stands in for a GPU). Runs on every pull request
    and every push to `main`. Changes that only touch Markdown or `docs/` skip
    it.
  - **Publish prebuilt dependencies** (pushes to `main`): builds the compiled
    third-party libraries once per change to their pinned versions and adds
    them to the `deps` release (`deps/README.md`).
  - **Flatpak** and **Publish release** (pushes to `main` and `v*` tags):
    builds the Flatpak and updates the rolling `nightly` pre-release, or, for
    a `v*` tag, creates a versioned release.
- `.github/workflows/update-prs.yml`: after a push to `main`, merges `main`
  into open pull requests that have fallen behind.

Build tools are installed by `tools/setup-cloud.sh`, the same script that sets
up a fresh Ubuntu machine by hand. `ccache` and the dependency bundle are
kept between runs with `actions/cache`.

## Pull requests from forks

Fork pull requests run the same Build and test job on a hosted runner. That is
safe because the runner is a fresh virtual machine, discarded afterwards, and
GitHub gives fork pull requests a read-only token and no secrets. The
repository never uses `pull_request_target` to run fork code.

## Repository settings to keep

These cannot be set in a workflow file, so check them in the repository's
Settings:

- Actions > General > Fork pull request workflows: require approval for all
  outside collaborators.
- Actions > General > Workflow permissions: read repository contents only (the
  jobs that publish releases ask for write access themselves).
- Never add a `pull_request_target` workflow that checks out a pull request's
  code.

## Other systems

On Arch Linux the packages that `tools/setup-cloud.sh` installs are, roughly:

    sudo pacman -S --needed cmake ninja gcc python glslang vulkan-swrast \
      libx11 libxext libxrandr libxcursor libxi libxss libxtst libxkbcommon \
      wayland wayland-protocols mesa libdrm libpulse dbus systemd-libs \
      ccache mold
