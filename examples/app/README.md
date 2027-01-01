# A page as an app

An app for iPhone and iPad that is one web view: the page's files and its network come from the app itself, by
[the carrier](../../modules/carrier) at a port of the device's own loopback.

```
node ../terminal/page.ts DIRECTORY page --network           # KERNEL and ESBUILD are files
mcpp run --target aarch64-ios-sim --pkg-format app          # in the simulator
mcpp run --target aarch64-ios --pkg-format app              # on a device
```

On a device the app is signed: `MCPP_DIST_APPLE_IDENTITY` and `MCPP_DIST_APPLE_PROFILE` name whose it is. It needs iOS 16.4,
the first whose web view has fixed-width SIMD. The port is the same each time, since an engine keeps a page's files by its
origin, of which the port is a part. After the app was suspended it listens again, and the page connects anew.
