# Releasing this fork

Use the local build/publish workflow described in
[docs/firmware-releases.md](docs/firmware-releases.md). The fork repository is
`lmartini/meshcore-loraota`, its development branch is `main`, and the v2.7.2
application release tag is `meshcore-v1.18-loraota-2.7.2`.

Commit all intended changes, including the version definitions and
[per-file release notes](docs/releases/meshcore-v1.18-loraota-2.7.2.md), then build:

```sh
make release-build RELEASE_TAG=meshcore-v1.18-loraota-2.7.2
```

After a successful build, tag that same commit and publish:

```sh
git tag -a meshcore-v1.18-loraota-2.7.2 -m "MeshCore LoRa OTA v2.7.2"
git push personal main
git push personal meshcore-v1.18-loraota-2.7.2
make release-publish RELEASE_TAG=meshcore-v1.18-loraota-2.7.2
```

The helper verifies the source tag and downloaded assets before making the
release public. Compilation does not establish hardware validation. See the
full guide for failures, retries, version consistency and artifact types.

Upstream GitHub Actions workflows remain available for the separate
`companion-*`, `repeater-*`, and `room-server-*` tag conventions; those are not
the local combined release procedure above. Bootloaders are released from their
separate repository.
