# Pinex Stage 6 — live regression fixes

The first live QEMU run exposed two behavioral issues that were not covered by the original Stage 6 host tests.

## 1. `cat` must read stdin when there are no operands

The shell pipeline itself was creating the pipe and wiring file descriptors correctly, but `/bin/cat` returned immediately when invoked without a pathname. It now copies stdin to stdout.

Example:

```text
echo hello | cat
```

Expected:

```text
hello
```

This also makes input redirection useful:

```text
cat < /tmp/a
```

## 2. `process_sleep()` must really block

The previous implementation only set `PROC_SLEEPING` and returned from the syscall. It also converted milliseconds to PIT ticks using the inverse formula.

The corrected implementation:

- converts `ms` to ticks as `ceil(ms * timer_hz / 1000)`;
- stores `sleep_until` using the current `timer_ticks()` value;
- yields to another runnable process;
- keeps the sleeper in `PROC_SLEEPING` while `process_yield()` switches away;
- lets `process_tick()` move the process back to `PROC_READY` at the deadline.

Therefore:

```text
hold 10000 &
```

should remain active for approximately ten seconds instead of immediately printing `hold: done`.

## 3. Foreground job signalling remains list-based

No change was made to the `process_t.is_foreground` field. The existing foreground PID list is retained because the low-level syscall resume path still uses that legacy field independently.

Ctrl-C/Ctrl-Z continue to target the foreground PID list:

```text
hold 10000
# Ctrl+Z
jobs
bg %1
fg %1
# Ctrl+C
jobs
```

## Regression tests

`make host-tests` currently passes:

```text
cat stdin regression: PASS
sleep timing regression: PASS (tick conversion + wake deadline)
acsh parser regression: PASS
TCP unit regression: PASS (active/passive handshake, data, FIN), tx=2
process-group regression: PASS (foreground, Ctrl-Z, SIGCONT, Ctrl-C)
```

A full QEMU boot/network test must still be run on a development machine with the project's required `nasm`, `xorriso`, and `qemu-system-x86_64` tools available.
