# Stage 7 follow-up: command history and append writes

## Changes

- `acsh` handles the keyboard driver's special `0x81` / `0x82` arrow values and ANSI `ESC [ A` / `ESC [ B` sequences used by serial terminals.
- History is newest-first. Up starts at index 0 and moves toward older entries; Down moves toward newer entries and restores the unfinished line saved before the first Up.
- Typing or backspacing after recalling a command exits history browsing, so a subsequent Down cannot unexpectedly overwrite the edited command.
- VGA ANSI `CSI 2 K` clears the complete current line; the shell redraw then returns to column 0 and reprints the prompt and recalled command.
- VFS honors `O_APPEND` for every write by moving the file offset to the current inode size immediately before writing. This fixes append-only records including `/home/live/.pmp/installed/index`.

## Verification

Run on the build host:

```sh
make host-tests
```

The suite includes history-navigation assertions in `test_acsh_parser.c` and a guard for the VFS append path.

Run in Pinex after rebuilding/rebooting the updated image:

```text
# Enter two or more commands, then tap Up repeatedly and Down to move back.
# Type a partial command first, tap Up, then Down; the partial input should return.
pmp install pmp-demo
pmp installed
```

`pmp installed` should show complete records for both `pmp-libdemo|1.0.0` and `pmp-demo|1.0.0`. The writable Stage 5 prefix is RAM-backed in this build, so old malformed index contents from a prior boot are not migrated.
