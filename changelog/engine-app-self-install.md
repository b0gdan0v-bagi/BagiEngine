# Editor app cannot update itself: a newer build is downloaded and replaced by hand

- Version: 0.57.0
- Entry: engine-app-self-install
- Date: 2026-12-19
- Bump: minor

## Added
- The downloaded macOS editor app updates itself from the engine's site: it signs in through the browser, downloads the newer build, checks its sha256, bundle id, build number and signature, replaces itself and restarts. A hand-made `latest.json` address still only offers the link.

## Migration
- Builds published before this change are replaced by hand once.
