# Windows: a refused connect to a loopback port is answered at once

- Version: 1.110.2
- Entry: loopback-refused-connect-slow
- Date: 2026-12-29
- Bump: patch

## Changed
- Windows: `BECore::Remote::Socket` sends no SYN again to 127.0.0.0/8, so a connect to a closed loopback port fails at once instead of after about 2 s. Other addresses keep the system's behaviour.
- Windows: a loopback listener of the engine has a backlog of 128 instead of 8. A burst at another loopback server with a short backlog is now refused at once, not retried.
