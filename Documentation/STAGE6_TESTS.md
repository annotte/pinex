# Pinex Stage 6 tests

This stage adds three connected features: shell pipelines/redirection, shell job control, and TCP sockets.

## Shell

```text
pmp repo | cat
cat < /var/cache/pmp/pmp-demo-1.0.0-x86_64.pmp > /tmp/demo.copy
cat /tmp/demo.copy >> /tmp/demo.concat
```

The shell supports `|`, `<`, `>`, `>>`, quotes, backslash escapes, and a trailing `&`.

## Job control

`hold` is a diagnostic userspace command which sleeps for a requested number of milliseconds.

```text
hold 10000 &
jobs
fg %1
```

While the foreground `hold` is running:

```text
Ctrl+Z
jobs
bg %1
fg %1
Ctrl+C
```

Expected behavior: Ctrl+Z changes the job to `Stopped`, `bg` resumes it, and Ctrl+C terminates the foreground job.

## TCP

Run the network target so the guest uses QEMU's slirp network:

```text
make run-net
```

On the host, in another terminal:

```text
python3 -m http.server 8000 --bind 0.0.0.0
```

In Pinex:

```text
tcpget 10.0.2.2 8000 /
```

`tcpget` exercises `socket -> connect -> send -> recv -> close` and the kernel TCP path exercises SYN/SYN-ACK/ACK, payload ACKs, retransmission, and FIN/ACK close.


## Stage 6 live-regression fixes

- `cat` with no pathname now copies stdin to stdout, so `echo hi | cat` works as a real pipeline.
- `process_sleep()` now converts milliseconds to PIT ticks correctly and actually blocks/yields until the deadline.
- Foreground process markers are synchronized with the global foreground PID list so `jobs`, `fg`, `bg`, Ctrl-C and Ctrl-Z share one consistent state.
