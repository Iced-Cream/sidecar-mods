# The Sidecar client mod on the expander (port plan WP2.2)

The Rytm side of Sidecar on the expander: one elekloader mod, `sidecar`, built on core-ar2 0.38 and expander-core's
`expander` mod. The same elemod runs flashed or loaded from +Drive `/mods` (every table is in the mod's RAM; the core
reads the payload with `core_payload` or `dl_payload_read`).

## State (2026-12-20)

Skeleton: host-tested against expander-runtime's model runtime, flashed and +Drive, and compiled for the Rytm. No
elekloader build, emulator gate or unit run yet (they need the stock file, so they run on the PC).

| Part | Where | What |
| --- | --- | --- |
| Machines | `sidecar.c` | PLAITS, JUNO, DAISYSP, 6-OP FM, MD and WAVETABLE as core-ar2 machines on every track, in 0.5.3's slots (PLAITS 44, JUNO 41, DAISYSP 51, 6-OP FM 40, MD 42, WAVETABLE 46) so 0.5.3 kits load with the same machines (decided 2026-12-20), engine expander-core's `xr_engine` |
| P1..P8 | `sidecar.c` | Each machine's knobs A..H as upstream 0.5.3's pages; sound index 9 (H) carries upstream's P8, 10..16 carry P1..P7, and `param` maps them back to the services' parameters 0..7. Each entry sets core-ar2 0.38's `CORE_MACHINE_ORDER`, so the hidden slots 40, 41 and 42 show A..H in that order too, where their stock machines shuffle A..G, and (0.42) CC 16..23 and NRPN 1:0..7 move A..H as on 0.5.3 |
| Looks and names | `sidecar.c` | Each knob draws as on 0.5.3's page (a dial, a centred dial, a level bar) through core-ar2's `CORE_MACHINE_LOOKS`, and ENG, PAT, INP, TBL and WARP read as names in place of the dial through 0.38's `CORE_MACHINE_FNS` (PLAITS' 17 models, DAISYSP's models and inputs, JUNO's factory patches A11..B88, 6-OP FM's voice number, WAVETABLE's bank and table, its warp modes), so a TEST slot's records no longer draw as the test machine's (WAVETABLE's CUT read ERR, SUB a number) |
| Voice requests | `sidecar.c` | One voice-group request per track, ranked 16 + track (Q33: the highest track shed first); the core writes the parts (Q30) |
| Routes | `sidecar.c` | One per track, the group into the voice's own input (TRK), aimed by the core at each grant; no hold |
| Reports | expander-core | 0021's report sites: `xr_engine` sends TRIG with P1..P8 on a trig, PARAM when a word changes (16-block gap), TRIG with velocity 0 on a release |
| Items | `items.toml` | The six render services (`services/`), packed into the payload, or offered by hash alone with `--hash-only` (D7) |
| 0.5.3's sounds | `sidecar.c` | A sound saved by 0.5.3 (no layout ID, one of the six machines) has its P1..P8 turned round once as it loads (`ev_store_adopt`), so it keeps its settings; the word offsets are inferred until the emulator gate (decided 2026-12-20) |
| 0.5.3's patterns | `sidecar.c` | In a project saved by 0.5.3 (no layout ID), each pattern's p-locks of P1..P8 on a track whose kit sound is one of the six are turned round the same way once the project has loaded (core-ar2 0.38's pattern `ev_store_adopt`, `core_pattern_locks_map`); core writes them into the stored project, so it happens once. A single pattern sent by SysEx is not turned |
| Records (Q46) | none here | Per-kit and per-pattern Sidecar data are the Pi's item records, keyed by expander-core on `core_x_id` + scope + core-ar2's handles and passed to the services by LIVE; the mod keeps no record versions |

What 0021 did that is now expander-core's: the report and its USB MIDI sending, the voice byte (the voice route
says which voice), `!NAME` marks, parameter write-back, track mute, quiet until hello (the core's bypass). The lag fix
of 0.5.3 is kept by construction: `xr_engine` returns at once for a track with no granted member, and nothing of this
mod runs per block.

## Not in the skeleton

- **PRE and POST outs**: routes from a track's group to expander-core's BOX RETURN service (WP2.4, expander-core
  branch `wp24-box-return`), with the hold that takes the track out of the Rytm's mix, and the per-track LEV, PAN and
  WID stage (R5). TRK only until then.
- **Pages**: declared machine pages for the core's drawer, SIDECAR and SYSTEM (WP6.1).
- **P9..P16** on the SMPL page (smpl_machines): MD's ENGINE, TYPE and LEV and WAVETABLE's second page play at the
  services' defaults until then.
- **Machines**: the sample machines (parked until the box pool), the user slots U1..U5 (WP8), the MIDI machine,
  poly tracks (WP1.4's group plays N).
- **Knob names**: MD's are generic (P1..P8); its TYPE-dependent names come with its page. Only MD's own page is
  ported: 0.5.3's untagged DIGIDRUM sounds (0.3.0's page, ENG and labels per engine) are legacy and not carried
  (decided 2026-12-20). JUNO's and 6-OP FM's
  project patch names and WAVETABLE's table names (0.5.3: the host's lists) are the control service's; until then
  PAT and TBL read as 0.5.3 does with no host.

## Build (PC)

    make -C expander-client/services                     # build/aarch64/*.exb
    python3 expander-client/tools/build_client.py --core <expander-core> --elek <elekloader with core-ar2 0.38> \
        --stock <stock 1.74 .syx> --services expander-client/services/build/aarch64 --out <folder> [--hash-only]

The full payload is about 1.1 MB (the six services); the hash-only elemod carries none of it.

## Test (cloud or PC)

    make -C expander-client/box/test test EXPANDER_CORE=<expander-core main> RUNTIME=<expander-runtime at its PIN> \
        ELEK=<elekloader>/elekloader/sdk/include
    make -C expander-client/box/test cross EXPANDER_CORE=... ELEK=...     # gcc-m68k-linux-gnu, mod.src.json's flags

Checked 2026-12-20 with expander-core main 446bd77, expander-runtime e32d1f5 and core-ar2 0.38 (elekloader fork
branch core-ar2-order-knob-ccs at b39f157): 88 passed; the Rytm object is 2.9 KB of code, 0.8 KB data, 1.0 KB bss, and imports
`sc_items`, `sc_conv`, `xr_engine`, `core_store_set`, `core_pattern_sound` and `core_pattern_locks_map`.
