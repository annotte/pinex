# Pinex Stage 7 — dependency-aware PMP and HTTP repositories

Stage 7 builds on the Stage 5/6 package manager without removing the local cache/index behavior.

## New commands

```text
pmp remote show
pmp remote set http://10.0.2.2:8000/
pmp update
pmp search demo
pmp repo
pmp info pmp-demo
pmp verify pmp-demo
pmp install pmp-demo
```

`pmp update <url>` also accepts the URL directly. The URL is saved under the writable home prefix at `/home/live/.pmp/repo/url`; the fetched index is cached at `/home/live/.pmp/repo/index`. Downloaded packages are cached under `/home/live/.pmp/cache`.

The remote repository serves an `index` file. Each row has six pipe-separated columns:

```text
name|version|arch|relative-or-absolute-package-path|dependencies|sha256
```

Dependencies are comma-separated; each item can be a package name or a version constraint:

```text
pmp-libdemo>=1.0.0,libc>=1.2.0,compat=2.0
```

Supported operators are `=`, `>`, `>=`, `<`, and `<=`. Versions use numeric dotted components (`1.10.0` sorts after `1.9.0`; missing trailing zero components are equivalent). The resolver selects the highest available version satisfying the constraint, installs missing dependencies first, detects dependency cycles/depth overflow, and refuses to remove a package still required by an installed package. If a required dependency is installed at an incompatible version, the current MVP reports an error instead of silently treating it as satisfied; upgrading/replacing installed package versions is a later stage.

## Build a small repository on the host

```bash
python3 tools/mkrepo.py /tmp/pmp-repo sysroot/var/cache/pmp/pmp-demo-1.0.0-x86_64.pmp sysroot/var/cache/pmp/pmp-libdemo-1.0.0-x86_64.pmp
python3 -m http.server 8000 --bind 0.0.0.0 --directory /tmp/pmp-repo
```

Boot the guest using the QEMU slirp network target:

```bash
make run-net
```

Then in Pinex:

```text
pmp update http://10.0.2.2:8000/
pmp search pmp
pmp repo
pmp install pmp-demo
pmp installed
```

The repo builder reads each PMP1 manifest, copies packages to `packages/`, and writes a SHA-256 digest into the index. The guest verifies that digest before using a downloaded package. A missing digest is accepted for backwards compatibility, but PMP prints a warning.

## Security boundary

This stage supports plain HTTP only: SHA-256 detects truncated/corrupted packages relative to the index, but HTTP does not authenticate the repository or its index. Do not use an untrusted network for privileged package distribution until repository signatures (or HTTPS plus a trust policy) are implemented. Package-signing is deliberately left for the security stage.
