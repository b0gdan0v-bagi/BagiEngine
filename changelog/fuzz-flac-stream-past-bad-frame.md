# A damaged FLAC file is equally long as a clip and as music

- Version: 1.90.9
- Entry: fuzz-flac-stream-past-bad-frame
- Date: 2026-12-28
- Bump: patch

## Changed
- A FLAC file played as music (`OpenAudioStream()`) ends at the first frame that cannot be decoded, as the same file does when it is loaded as a clip. Before, the music went on from the next good frame. Intact files sound as before.
