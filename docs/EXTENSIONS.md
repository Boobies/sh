# Shell extensions

This version of `sh` implements no shell language extensions beyond
POSIX.1-2024.

POSIX explicitly permits the [`time` reserved word](IMPLEMENTATION.md#timing-a-command)
and [redirection locations](IMPLEMENTATION.md#redirection-locations).
The [implementation guide](IMPLEMENTATION.md) describes how `sh` handles
these optional features and other cases where behavior can vary between
conforming shells.
