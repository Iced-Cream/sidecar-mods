# Licensing of the expander-client branch

Decided 2026-12-16 (port plan D11).

Every piece is GPL "or later":

| Part | Licence |
|---|---|
| upstream sidecar-firmware and sidecar-mods (this repository's base) | GPL-2.0-or-later |
| the Expander runtime and expander-core | GPL-2.0-or-later |
| WAVETABLE (Vital-derived) | GPL-3.0-or-later |
| the Pi kernel image (through Circle) | GPL-3.0-or-later |

The port's own services and both elemods are published as **GPL-3.0-or-later**, with source in this repository
(branch `expander-client`) and the pinned sidecar-firmware branch. GPL-2.0-or-later code may be combined into a
GPL-3.0-or-later work; the combined result is distributed under GPL-3.0-or-later. Files copied unchanged from upstream
keep their own notice; `UPSTREAM.md` (added with the first copy) records the upstream commit of each copied folder.

Rules for this branch:

1. **SPDX line.** Each new source file starts with `SPDX-License-Identifier: GPL-3.0-or-later`; a file copied from
   upstream keeps `GPL-2.0-or-later`. CI (`expander-client/tools/check_spdx.py`) checks this.
2. **Plugins.** Each plugin's licence is checked when it is wrapped (`plugins/describe.py` refuses one it does not know). One not compatible with GPL-3.0-or-later stays out
   of the release. Noise Plethora's NP FIBO holds an algorithm under CC BY-SA 4.0, which goes into GPL version 3 only, so
   that one package is GPL-3.0-only (`plugins/catalog.json`; decided 2026-12-22, it stays in the release).
3. **No firmware.** No Elektron firmware, stock code bytes, extracted tables or disassembly in any file or commit
   (CI guards the file types; review covers the rest).
4. **Publishing check.** Before anything on this branch goes public, every tracked file and commit is checked for the
   items in rule 3.

The root `LICENSE` (GPL-2.0 text) and `NOTICE` stay as upstream has them. The GPL-3.0 text is added at the first release
of a GPL-3.0-or-later artifact.
