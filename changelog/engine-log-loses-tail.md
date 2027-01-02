# The last lines of a frame and of a run are in engine.log

- Version: 1.132.1
- Entry: engine-log-loses-tail
- Date: 2027-01-02
- Bump: patch

## Changed
- A clean exit ends the log with the line `App stopped`. A log without it is of a run that did not get through its shutdown.
- What the frame end hooks and the deferred control calls log is in `engine.log` when their frame ends, not after the next one, which a program that draws on demand may run much later.
