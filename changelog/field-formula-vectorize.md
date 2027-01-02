# A formula over a field of cells runs about 1.6 times faster

- Version: 1.134.1
- Entry: field-formula-vectorize
- Date: 2027-01-02
- Bump: patch

## Changed
- The block programs of `CompileField` run their arithmetic vectorised: the energy and derivatives of an anisotropy take 5.5 ns a cell in place of 9.0 (Apple M4 Pro, Release, one thread). The results keep their bits.
