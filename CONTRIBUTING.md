# Contributing to Pocket-E1

Contributions, bug fixes, new original pixel creatures, mini-games, and hardware research notes are very welcome!

## Ground Rules

1. **Original / Openly Licensed Content Only**:
   - All pixel art, sprites, icons, voice scripts, music melodies, and stories submitted to this repository **must be 100% original work, Public Domain, CC0, MIT, or SIL OFL-1.1** (with proper attribution in `THIRD_PARTY_NOTICES.md`).
   - Do **not** submit third-party copyrighted game/anime characters, copyrighted song melodies, proprietary OS font files/bitmaps, reverse-engineered private music-platform APIs, or unauthorized broadcast stream URLs.
2. **Zero Personal Data or Secrets**:
   - Never include real API keys, tokens, Wi-Fi SSIDs/passwords, Bluetooth MAC addresses, personal paths (`/Users/...`), or private IP addresses in code, tests, or screenshots.
3. **Code Quality**:
   - C code targets strict C11 with `-Wall -Wextra -Werror`.
   - Run `make test` and `make sim` before opening a pull request.
   - If modifying ARM64 device code, verify `make arm64` passes the `GLIBC <= 2.26` ELF symbol audit.
4. **License**:
   - By submitting a pull request, you agree that your contributions will be licensed under the repository's [MIT License](LICENSE).
