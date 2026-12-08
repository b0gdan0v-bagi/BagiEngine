# BECore core: the Low review findings fixed or answered

- Version: 0.43.0
- Entry: review-low-core
- Date: 2026-12-08
- Bump: minor

## Added
- `IDeserializer::QuotableValue`: a value cut and cleaned of control characters, for a message that quotes untrusted text.
- `BECore::SplitMix64Finalize` and `kSplitMix64Step`, the one SplitMix64 of the engine.

## Changed
- `StringUtils::GetHash` is FNV-1a over bytes on every platform; cooked files with the old hash function id are rehashed by their reader.
- Reflected readers start each load clean, `ParseAttribute` is strict, reflected containers skip null pointers, report a duplicate map key inside its entry and reset the tail of an array.
- Overlapping loads of one path hand out one resource.
- Loggers and assert handlers share one connect-by-priority and find-by-type; `DebugBreakHandler::_enabled` is no longer reflected (the config's `enabled` is still read).
- `.clang-format` has `InsertBraces: true`: every `if`, `for` and `while` has braces.
- `StringUtils::hashOffset` / `hashPrime` are deprecated. Adapt: use `kHashOffset` / `kHashPrime`.
- `overload` is deprecated. Adapt: use `Overload`.
- The `const` overloads of `XmlConfig::LoadFromVirtualPath`, `LoadFromFile` and `LoadFromString` are deprecated. Adapt: load into a non-const `XmlConfig`.

## Breaking
- `FunctionRef` cannot be assigned a callable or a function pointer after construction (it dangled). Adapt: construct a new `FunctionRef` where the callable lives.
- `GetHash` of non-ASCII text gives a new value on macOS, x86 and the web (they now agree with Android). Adapt: a game that stored such a hash (for example a digest of names) computes it again.
- Removed without a deprecated name (no game used them): `PoolStringEqual`, `StaticPoolStringEqual`, `BECore::DebugBreak()`, `LogEntry::MaxMessageSize`, `LogRingBuffer::Mask`, `LogColorReset`, `RingSnapshot::kNanosecondsPerMillisecond`, the `site` parameter of `AllocTracker::EnterNoAlloc`, `ParticleRandom::kGamma` / `kMixA` / `kMixB` / `kMixShiftA`..`C`, the unused accessors of the log sinks. Adapt: `ENGINE_DEBUG_BREAK()` for a break, the `ProfilerClock` unit constants, `SplitMix64Finalize`.
