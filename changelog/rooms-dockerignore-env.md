# Room server image: .env and signing keys stay out of the Docker context

- Version: 0.34.9
- Entry: rooms-dockerignore-env
- Date: 2026-12-03
- Bump: patch

## Changed
- A Docker build of the room server from a checkout no longer copies its `.env` files and signing keys into a layer of the build stage. The finished image never held them; a build stage image or a build cache made before this may, so remove those.
