---
name: feedback-german-texts
description: the launcher's German texts (runtime/launcher_de.c) are written by hand with every English one; no Crowdin here
metadata:
  type: feedback
---

Every new launcher text gets its German version in `runtime/launcher_de.c`
in the same change, in the file's "Sie" form, and the German page is
looked at in a screenshot (German runs longer and must fit the scroll).

**Why:** this project has no Crowdin; the global "edit only the English
source" rule does not apply here. The owner asked for the complete German
texts outright (2026-12-08).

**How to apply:** add `launcher_de.c` entries next to `launcher_en.c`
ones; for a test set `launcher_language=de` in the scratch `settings.ini`.
