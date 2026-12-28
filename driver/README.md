# Floofy's virtual display

A Windows driver that adds displays without a monitor, in any size. A slave uses it while the
master looks at its screen, so that its desktop has the size of the master's window.

It is [SudoVDA](https://github.com/SudoMaker/SudoVDA) by SudoMaker at commit
`a4b09fa2aa731a964d0cb5d139cb1e6240e4da12`, which is based on Microsoft's
[Indirect Display Driver Sample](https://github.com/microsoft/Windows-driver-samples/tree/main/video/IndirectDisplay).
The first commit in this folder has their code unchanged. Different here:

- names and identifiers of its own, so it does not get in the way of SudoVDA on the same PC;
- `FloofyDisplay.h`, how Floofy talks to it, with a request that resizes a display in place;
- only SYSTEM, administrators and the user at the PC may add displays.

It runs in user mode, so a crash cannot take Windows down.

## Building and signing

`.github/workflows/driver.yml` does both, and the result is committed to `third_party/floofydisplay`.
Floofy's own build only copies it from there, so it does not change with every release. After a
change here: push it, wait for the "Driver" workflow, and commit the files of its artifact.

Windows only installs a driver whose signer it trusts. The workflow makes a new certificate for
every build, signs with it and throws the private key away together with the build machine. Turning
the virtual display on in Floofy's settings makes Windows trust that certificate. As its key is
gone, nothing else can ever be signed with it. Turning it off removes the certificate again.

## Licence

SudoMaker's changes: MIT, or CC0 / public domain. Microsoft's sample: Microsoft Public License
(MS-PL), see `LICENSE.txt`.
