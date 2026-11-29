# AI log

Honest record of what an AI assistant (Claude Code) wrote and what I did myself.

## Week 12

### Phase 0: repository setup (29.11.2026)

What the AI did:
- Created this repository from an empty folder (`git init`).
- Wrote **stand-in** headers `skeleton/frame.h`, `skeleton/netio.h`, `skeleton/peers.h`
  from the declarations in my prompt, because I did not have the official
  handed-out headers on my machine. Each is marked `STAND-IN` at the top.
- Put a clearly marked **placeholder** XOR key in `week12/classkey.h`.
- Created `.gitignore`, `README.md`, this file, `.github/workflows/ci.yml` and a
  top-level `Makefile` that delegates to `week12/`.

What I did:
- TODO: copy the official skeleton headers over the stand-ins.
- TODO: paste the real class key into `week12/classkey.h`.
- TODO: create the GitHub repository and add it as the remote.
