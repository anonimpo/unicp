# Changelog

## Unreleased

- Fixed OSC 52 text streaming so Base64 padding is only emitted at the end of the payload.
- Fixed `--as-data-uri` to encode the full data URI as the OSC 52 clipboard payload.
- Changed iTerm2 SSH image handling to report unsupported clipboard copying instead of emitting a display-only OSC 1337 sequence.
- Reaped clipboard helper child processes when pipe writes fail.
- Added regression tests for streaming Base64 encoding and `SSH_CONNECTION` detection.
- Corrected README MIME support notes to match the implemented PNG, JPEG, and GIF detection.
