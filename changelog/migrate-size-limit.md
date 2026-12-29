# Migrate takes the size and depth limits of the engine's XML readers

- Version: 1.100.1
- Entry: migrate-size-limit
- Date: 2026-12-29
- Bump: patch

## Changed
- Experimental: a migration takes the XML limits of the engine's readers, 4 MiB a document in place of 16 MiB. A content file, a document or a project manifest over the limit fails the run by its name, so a project that holds one is not opened; before, the run migrated it (or passed over the manifest) and the engine refused the file at load.
- Experimental: a file that a migration would grow over that limit is not written and fails the run by its name.
- Experimental: `Migrate::kMaxXmlDocumentBytes` and `Migrate::kMaxXmlDepth` are deprecated; use `ReaderLimits::kMaxXmlDocumentBytes` and `ReaderLimits::kMaxXmlNesting`.
