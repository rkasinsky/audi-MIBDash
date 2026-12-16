# Contributing

Use English or Russian. A small reproducible example is more useful than a complete vehicle log.

## Reporting an issue

Include the affected page, software versions, what you expected and what happened. For timing issues, include the duration, number of **fresh** samples and longest gap. Mention whether the result came from the simulator or a stationary test.

Use synthetic packets like the [protocol examples](docs/protocol.md). Remove identifiers, account names, Wi-Fi credentials, Bluetooth addresses, device IDs, VINs, location, trip history and photo metadata. Never attach raw serial output, diagnostic exports, private keys, firmware backups or a populated `secrets.h`.

## Licensing

Read the [component licenses](LICENSE.md) before contributing. Only submit changes you have permission to share under the applicable terms. The firmware and Java patch have separate licenses.

## Changing the code

1. Run `./tools/check.sh` from the repository root.
2. For Java changes, use [the pinned MIBDash checkout](docs/build.md#mmi-application). Keep changes under `mmi/`. Stage new source and test files there before regenerating the patch.
3. Run the applicable build and [simulator tests](docs/build.md#simulator). State which checks ran and which still require hardware.
4. Review the staged diff and the full commit range for private data and unrelated files.

To regenerate the patch after reviewing the changes in the dependency checkout, run this from the project root.

```sh
git -C upstream/MIBDash diff --binary ae48d86153704f53910bdff5484cee1267a16699 -- mmi > patches/crec-allroad.patch
```

Review the patch in a fresh checkout before sharing. Do not include third-party binaries or generated installation media.
