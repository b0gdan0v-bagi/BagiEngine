# Materials: the first SetParameter() of a prepared material allocates nothing in a warm frame

- Version: 0.50.9
- Entry: renderer3d-material-warm-frame-alloc
- Date: 2026-12-14
- Bump: patch

## Changed
- `MaterialResource::SetParameter()` on a prepared material no longer allocates: packing the block reserves room for every value it can write, so a warm frame that writes material parameters stays at zero allocations. Adapt: nothing to do.
