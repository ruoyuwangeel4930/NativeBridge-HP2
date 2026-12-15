# Additional Windows imports

[extra.c](extra.c) and [format.inc](format.inc) fill registration gaps for the supported image. The host registers the PCRecomp tables and graphics, input and timer adapters first. It then calls `nb_extra_register()` and resolves static imports.

Always check whether the PE imports by ordinal. A library name plus ordinal can identify a different function across Winsock revisions, even when a parser also supplies a name. The mobile build disables networking. It has no Internet permission.

The Mac resolver test covers 37 additional slots, including 29 WS2_32 ordinals. Run `bash mobile/imports/check.sh` after preparing dependencies to exercise synthetic file and Unicode path cases, local socket behavior and offline handling. Use the [IAT audit](../check/README.md) to compare actual registrations. Binding alone says little about behavior in a race.
