# Build and publish firmware releases

The root Makefile selects matching legacy and HSM receiver builds from the [shared board settings](LoRaOTA-receiver-ports.md).
Legacy filenames in `../../firmware` use `COMPANION_VERSION` and `REPEATER_VERSION`.
HSM version strings come from `hsm/platformio.ini`.
Ordinary `make` and `make install` never contact GitHub.

## Targets

| Command | Action |
| --- | --- |
| `make` | Incremental builds for the existing selection |
| `make install` | Build and copy the existing named files to `../../firmware` |
| `make install-Heltec_E290_repeater` | Build and copy only the standard E290 repeater application BIN |
| `make install-Heltec_E290_2W_repeater` | Build and copy only the E290 2W repeater application BIN |
| `make check-loraota` | Check the resolved PlatformIO configuration for repeater and sensor receivers |
| `make release-list-combined` | List HSM images and legacy LoRaOTA receivers |
| `make release-build-combined RELEASE_TAG=TAG RELEASE_GUIDE=../HSMv1-User-Guide.pdf` | Stage the combined release with one PDF |
| `make release-build-hsm RELEASE_TAG=TAG` | Stage HSM images only |
| `make release-build RELEASE_TAG=TAG` | Clean-build each selected environment; stage a complete release |
| `make release-build-companion RELEASE_TAG=TAG` | Stage legacy and HSM companion images |
| `make release-publish RELEASE_TAG=TAG` | Upload, verify, then make that staged release public |

`release-build` uses the same environment/filename definitions as `install`,
including the application BINs extracted from paired nRF52 DFU ZIPs.
The full legacy set produces 69 firmware files including six companions. The full HSM profile adds 141. The combined selection omits those six legacy companions and produces 204 files.
It does not scan an existing firmware directory or include unrelated old images.
Builds are sequential, preserving the original dependency-sharing behavior.

Standard E290 hardware uses `Heltec_E290_repeater_<REPEATER_VERSION>.bin`.
Full releases also include `Heltec_E290_2W_repeater_<REPEATER_VERSION>.bin` for the
[E290 with the Ebyte E22-900M33S](../variants/heltec_e290_2w/README.txt).
This ESP32 application image is specific to the modified 2W radio hardware.

## Verify LoRaOTA receivers

Run `make check-loraota` before a release. It checks the actual PlatformIO flags,
receiver sources and board layouts. Normal Makefile builds and the release helper
also check the application marker, board ID, flash layout and command strings.
Relay-only HSM builds can forward an update without accepting one themselves.

| Make command | PlatformIO receiver environment |
| --- | --- |
| `make Xiao_S3_WIO_repeater` | `Xiao_S3_WIO_repeater_loraota` |
| `make Xiao_S3_WIO_sensor` | `Xiao_S3_WIO_sensor_loraota` |
| `make Xiao_S3_WIO_hsm_repeater` | `Xiao_S3_WIO_hsm_repeater` |

The original Make names, install commands and output filenames are preserved.
When using `pio run -e` directly, use the environment in the right column.
The stock XIAO S3 WIO repeater and sensor environments omit the receiver. The separate Xiao_S3 board uses ID 4008. Older images
could report `LoraOTA` even when they lacked the command.

Both XIAO S3 roles use board ID 3233. Check the role in the filename and the
installed 8 MB partition layout. After updating, run `loraota status` and
confirm `slots=ok`. A device returning `Unknown command` needs a supported
installation path such as the existing Wi-Fi updater before it can accept
a LoRaOTA transfer.

The RAK3401 sensor leaves the RAK13001 relay disabled. Its radio uses WB_IO4
for SX1262 reset and the board has no WB_SW1 input.

## One-time setup

Apply the complete receiver patch to your MeshCore-git checkout. Commit these changes BEFORE
building a release. Python 3, Git, PlatformIO and GitHub CLI (`gh`) are required.
The default PIO executable remains `~/.venvs/meshcore/bin/pio`.

```sh
git add Makefile tools/firmware_release.py docs/firmware-releases.md tests/firmware_release/test_release.py
git diff --cached --stat
git commit -m "Add local firmware builds and GitHub release publishing"
git push personal main
gh auth status
```

GitHub CLI uses an existing `GH_TOKEN` or `GITHUB_TOKEN` when present. The account
or token must have permission to create releases/upload assets in
`lmartini/meshcore-loraota` (fine-grained token: repository Contents write).
The repository must be public; the script does not change visibility.
Never put credentials in the Makefile, release notes or source files.

## Build and publish a version

Choose a NEW tag name for each release. Example, from the repository root:

```sh
git status --short
make release-build RELEASE_TAG=meshcore-v1.19-loraota-2.7.3

# Only after all builds succeed, tag the same source commit:
git tag -a meshcore-v1.19-loraota-2.7.3 -m "MeshCore LoRa OTA v2.7.3"
git push personal main
git push personal meshcore-v1.19-loraota-2.7.3
```

The tag must identify the source commit being built. If that example tag already
exists, choose the next unused release number; do not move a published tag.
`release-build` requires a clean source checkout, including no untracked files or
modified submodules. Commit intended source, or move unrelated files outside the
checkout. Normal ignored PlatformIO build files are not considered source edits.
This is not a hermetic build: external toolchains, ignored files and environment
settings remain the operator's responsibility. Do not embed local Wi-Fi passwords.

The complete output is staged in:

```text
../../firmware/releases/meshcore-v1.19-loraota-2.7.3/
```

It contains selected firmware files, `SHA256SUMS.txt`, `build-manifest.json` and
`RELEASE_NOTES.md`. The manifest records the source commit, UTC build time,
PlatformIO version, environments, asset sizes and hashes. Version variables
control output filenames; they do not automatically change firmware-internal
version strings. Keep source version definitions consistent with release notes.

If `docs/releases/<RELEASE_TAG>.md` exists and is tracked by Git, its contents
are appended to the generated release notes before checksums are calculated.
This supplies the change summary and per-file descriptions to the public GitHub
release without editing staged files. Write and commit those notes before the
build; do not edit staged RELEASE_NOTES.md or SHA256SUMS.txt afterward.

A build failure stops staging, removes the incomplete temporary directory, and
uploads nothing. An existing complete release directory is never overwritten.
Normal `make install` output is left intact. Release builds clean the selected
PlatformIO outputs, so they take longer than ordinary incremental builds.

Inspect/test the binaries. When ready to publish:

```sh
make release-publish RELEASE_TAG=meshcore-v1.19-loraota-2.7.3
```

This command explicitly authorizes public publication. It:

1. Verifies the local file set, manifest and SHA-256 checksums.
2. Confirms the repository is public and its release tag resolves to the built commit.
3. Creates a draft release on that existing tag; it does not create or move tags.
4. Uploads only the staged assets; it does not overwrite existing release assets.
5. Downloads the assets into a temporary directory and verifies their contents.
6. Rechecks the tag, then publishes the release and prints its URL.

No additional manual approval is required by the helper. Draft staging is used
internally to avoid advertising incomplete uploads. Download verification needs
network bandwidth roughly equal to the upload size and temporary disk space.
GitHub also provides its normal source ZIP/tar downloads from the release tag.

## Failures and retries

If a release already exists, creation fails rather than overwriting it. If upload
or verification fails, inspect the draft in GitHub Releases: it may contain a
partial asset set. After confirming it is an incomplete draft, delete that draft
in GitHub (keep its tag) and rerun `release-publish`. Never delete an already
published release merely to replace different firmware under the same tag; use
a new release tag instead.

Do not edit staged files after building: checksums intentionally reject changes.
For source changes, commit and create a new tag/build. If only release prose needs
editing, use GitHub's release description editor after publishing; retain the
attached manifest and checksums as the build record.

The default repository is `lmartini/meshcore-loraota`. Overrides:

```sh
make release-build RELEASE_TAG=my-release PIO=/path/to/pio RELEASE_DIR=/path/outside/source/releases
make release-publish RELEASE_TAG=my-release RELEASE_DIR=/path/outside/source/releases
```

`RELEASE_REPO`, `PYTHON` and `GH` can also be overridden. Use the same repository
and release directory for build and publish. Do not switch repository names after
staging; the manifest binds the intended destination.

## Image types

The existing BIN outputs are application-slot binaries, not combined first-install
ESP32 images. Initial installs/layout changes may require bootloader/partitions
through PlatformIO or another complete installation procedure. nRF52 ZIP outputs
are application DFU packages; the extracted application BINs are for paired direct
LoRa OTA receivers. No nRF52 bootloader/SoftDevice release is produced here.
A separate bootloader release workflow needs its own Makefile and artifact list.

## Verification of this tooling

Run the offline tests with:

```sh
env PYTHONDONTWRITEBYTECODE=1 python3 tests/firmware_release/test_release.py
```

Tests use real temporary Git repositories and simulated PlatformIO/GitHub actions.
They cover success, ZIP extraction, dirty sources, stale/duplicate assets, failed
builds, checksum corruption, incorrect remote tags, partial uploads and download
verification failures. These are tooling tests, not firmware compilation or actual
GitHub uploads. The supplied 16 environments still need to compile on your machine.

CLI references: https://cli.github.com/manual/gh_release_create,
https://cli.github.com/manual/gh_release_upload,
https://cli.github.com/manual/gh_release_edit.
