# 2D physics: a body type written before its body exists is not missed

- Version: 1.89.2
- Entry: physics-worlds-common
- Date: 2026-12-28
- Bump: patch

## Changed
- 2D physics: a `bodyType` written to a body that was refused or not made yet takes effect at the next step, as it does in 3D.
- Engine code: the rules the 2D and 3D physics worlds share and the strict read of an XML asset (`BECore/Reflection/StrictDocument.h`) exist once; the binary formats read and write through `BECore/Utils/ByteStream.h`.
