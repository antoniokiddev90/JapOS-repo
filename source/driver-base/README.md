# driver-base

The 30 loadable `.jmod` hardware drivers of JapOS as a `pkg` package.
Driver sources live in the JapOS repository under `userland/drivers`;
`build.sh` builds them with `make modules` in a JapOS checkout
(`JAPOS_DIR`, default `../japos` next to this repository) and stages
the package: `lib/modules/*.jmod` plus `modules.index`, installing to
`/usr/lib/modules`, which `modctl` searches before `/lib/modules`.

Build and pack:

```sh
source/driver-base/build.sh
python3 ../japos/tools/mkpkg.py src/driver-base --repo .
```
