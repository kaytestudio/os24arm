# Comment style

- Write comments for the next maintainer. Explain why something is done or call out a non-obvious constraint.
- Keep comments short and natural. Don't narrate the code or repeat what the name and implementation already make clear.
- Avoid canned introductions, conversational filler, and claims such as "robust" or "comprehensive".
- Keep useful protocol, hardware, compatibility, and safety details; clarity matters more than making every comment short.
- Leave imported or generated files' comments alone unless changing that code requires it.

# Commit subjects

- Write the subject as a plain sentence about what changed, not a tag prefix. Vary the opening - "Add" over and over reads like a changelog bot, and both detectors (aidetect.py, is-this-vibecoded) count repeated first words.
- Keep the subject under about 72 characters; the body carries the reasoning, as the squash messages already do.
