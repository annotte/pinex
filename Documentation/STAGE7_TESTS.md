# Stage 7 regression checks

Run the host-side suite with:

```bash
make host-tests
```

It covers prior Stage 6 shell/process/TCP regressions plus version comparisons, dependency syntax, SHA-256 known-answer vectors, and the repository generator's manifest/index/digest output.

For the live network path, use `make run-net`, host `python3 -m http.server 8000 --bind 0.0.0.0 --directory /tmp/pmp-repo`, and the commands in `STAGE7_PMP_REMOTE.md`. A successful test must show:

```text
pmp: repository index updated (2 x86_64 packages)
pmp: downloaded pmp-libdemo 1.0.0
pmp: installed pmp-libdemo 1.0.0
pmp: downloaded pmp-demo 1.0.0
pmp: installed pmp-demo 1.0.0
```

The exact first line's package count depends on how many package versions are placed in the repository. This environment can run host regression tests and target compilation, but not interactive QEMU packet/boot testing if QEMU or the assembler/image tools are missing.
