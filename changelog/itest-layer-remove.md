# Remove the runtime ITest layer; its config check becomes a gtest

- Version: 1.97.0
- Entry: itest-layer-remove
- Date: 2026-12-29
- Bump: minor

## Changed
- The runtime test layer is removed, with no deprecated step: `ITest`, `TestManager`, `Tests::TestList` (`BECore/Tests/`), `CoreManager::GetTestManager()`, `ConfigNames::tests` and `config/TestsConfig.xml`. The layer was internal, and by the owner's decision the two names and the config that led only to it count as part of it, so the major version stays. An app with an `ITest` of its own no longer builds, and its `TestsConfig.xml` is no longer read; a file left behind does no harm. Adapt: write the check as a gtest of the app's own (`be_add_app_tests`, `EngineEnvironment::EnsureCoreServices()`), delete the `BECore/Tests` includes, `config/TestsConfig.xml` and, in a config files test, its `TestsConfig` reader.
