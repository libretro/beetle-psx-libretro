# OpenBIOS

`openbios.bin` is the standard BIOS image shipped in PCSX-Redux
Windows x64 development build **36485.20261231.52**, published on 2026-12-31.
The package and source revisions are recorded below.

- [PCSX-Redux downloads](https://distrib.app/pub/org/pcsx-redux/project/dev-win-x64)
- [Exact package](https://distrib.app/storage/assets/43e/abb/dc2/ba45e81e7ee1ebf0d6c2d0cb3e141ef733f6fc18e6013059bd30697/pcsx-redux-nightly-36485.20261231.52-x64.zip)
- PCSX-Redux source: `0c60321fb843dcae43f6f5fb0a6441cbe141b284`
- OpenBIOS/Nugget source pinned by that build: `3e537c1d05520049582cd2b07c628f5c7d96d2d0`
- `openbios.bin` SHA-256: `bd27436fb78f1316a472794aeb43f72c84e0759e6bf0565d9e11d5b2ce1da01c`

`openbios.bin` is that image unchanged.

`openbios.bin.h` is the image as one zstd frame (`tools/openbios/pack.c`),
which the core decodes straight into the BIOS ROM. Regenerate it after
replacing the binary:

```sh
sh deps/openbios/convert.sh
```

OpenBIOS is distributed under the MIT license in `LICENSE.txt`.
