# No link to live players: no crash reports, no gameplay events, no feedback from inside the game

- Version: 1.7.0
- Entry: player-telemetry
- Date: 2026-12-23
- Bump: minor

## Added
- Telemetry channel (`CoreManager::GetTelemetry()`, `src/Modules/BECore/Telemetry/`): records of a run wait in the app's save folder, with a size limit, and go to a server in pieces with retry. It is closed until the app opens it and records nothing until the player says yes. What is collected and how to switch it on: `docs/guide/telemetry.md`.
- An app's own events: a struct with `BE_EVENT` and `BE_REFLECT_FIELD` members, sent with `Telemetry::Send`.
- Session records (start, load time, summary) and crash reports of the desktop and the page, sent at the next start; failed assertions are reported too.
- Consent question and privacy screen (`TelemetryConsentComponent`, `assets/ui/consent.ui.xml`) with a request to delete the player's data, and a feedback form with a screenshot, the last log lines and the state of the app (`assets/ui/feedback.ui.xml`). The words are the app's string table.
- Transports for the desktop, the page and Android. A build gets its server from `BAGI_TELEMETRY_URL_<target>` and `BAGI_TELEMETRY_KEY_<target>` at configure; without an address nothing leaves the device. The engine brings no receiving server; its contract is `src/Modules/BECore/Telemetry/RECEIVER.md`.
- `tools/telemetry`: downloads what a receiver holds and reports session numbers, feedback, the app's events and crash groups with readable stacks from the kept symbols of a build, and files todo entries for new crash groups.

## Changed
- An Android app now asks for the permission `INTERNET` in its manifest, also when the build has no telemetry server; the player sees no prompt for it.
