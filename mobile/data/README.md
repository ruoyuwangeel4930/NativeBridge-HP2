# Local game data

The public-facing entry point is [build-apk](../../README.md#build-an-apk). To validate a directory only, use `./build-apk "/path/to/NFSHP2" --check`.

## Selection and verification

[pack.py](pack.py) selects the supported executable by SHA-256. For an installed game, the digest of the sorted relative filenames must match the supported layout. For extracted media, the packer checks the manifest digest and uses the listed files in approved directories. The archive excludes installers, system DLLs and cinematics.

Only recognized resource types are accepted. The packer checks relocatable MIPS data objects for unexpected sections and rejects nonempty script files. It verifies a separate digest over the original names and contents of the 23 soundtrack files and music configuration. These checks do not replace source verification.

## Extraction and upgrades

The private `retail.nbp` archive uses an `NBPK002` header and a table of names, lengths and per-file CRC32 values. The table SHA-256 identifies the cache generation. APK signing authenticates the packaged content. [extract.c](extract.c) checks paths, lengths and checksums before publishing a validated directory by rename. Saves live separately. Old cache generations may occupy space on the device.

| Code | Failure area |
| --- | --- |
| -1 | Invalid path parameters |
| -2 to -3 | Header or table |
| -4 | Private storage or locking |
| -5 to -7 | Cache, write or extraction |
| -8 to -9 | Android context or asset access |

The audio migration removes only an empty, single-link legacy marker at its expected private location. It leaves real user data and symlinks alone.

## Regression test

After a full build, run `NB_DISC_DIR="/path/to/NFSHP2" bash mobile/data/check.sh`. It checks extraction against staging byte for byte, concurrent access, cache reuse, invalid archives, prior-version migration and save preservation. The private report is under `out/mobile/data/test/`.
