# Caldera Design System

**Status: selected direction; design specification in progress.**

## Brand

- Name: **Caldera**
- Brand line: **A desktop with depth.**
- Personality: elemental, engineered, warm under pressure, contemplative
- Core metaphor: heat, pressure, strata, light, and settling
- Mark: a broken caldera ring with a small ember core
- Wordmark: wide geometric uppercase lettering with deliberate spacing

## Color tokens

| Token | Hex | Use |
| --- | --- | --- |
| `caldera-obsidian` | `#101214` | boot field, base desktop, deep surfaces |
| `caldera-basalt` | `#25292B` | primary panels, shell surfaces |
| `caldera-ash` | `#72777A` | secondary text, inactive seams |
| `caldera-fumarole` | `#E9ECE8` | primary text and high-contrast marks |
| `caldera-ember` | `#FF6A2A` | focus, progress, active state |
| `caldera-magma` | `#FFB14A` | warm secondary accent |
| `caldera-mineral` | `#A9D7C5` | secondary accent, success, accessibility variant |

## Typography

The platform will ship with a small, licensed or original font set rather than depending on a host font.

- Display: wide geometric sans, uppercase-friendly, used for the wordmark and major shell labels.
- Text: humanist sans with strong small-size legibility, used for system UI and applications.
- Utility: no separate monospace dependency in the visual system; diagnostic text may use a bundled developer font later.

## Surfaces and geometry

- Prefer monolithic surfaces over nested cards.
- Use mineral seams, alignment, and spacing before shadows.
- Use radius sparingly; Caldera should feel carved and architectural, not soft or glossy.
- Keep glow localized to active ember states and live motion.
- Motion should suggest pressure, release, and settling.

## Named system surfaces

- **Strata** — global shell, workspace and system status rail.
- **Vault** — native file and storage manager.
- **Field** — native reading/browser application.
- **Climate** — system settings and environmental modes.
- **Command** — app launcher, search, and action shelf.

## Asset requirements

Every production asset must be original or generated specifically for Caldera and must have a source record.

- Boot mark and wordmark
- Static wallpaper and procedural/live wallpaper source
- App, system, file-type, and status icons
- Cursor set, including high-contrast variants
- Installer and recovery artwork
- Empty, loading, ready, warning, and error states
- SVG/vector source, PNG/WebP exports, and multiple icon sizes
- Reduced-motion and high-contrast variants

## Accessibility baseline

- Never encode state using ember color alone.
- Provide filled/high-contrast icon variants.
- Respect reduced-motion and high-contrast preferences at the compositor level.
- Keep text and controls legible against basalt surfaces.
- Ensure focus, selection, and error states have shape or pattern cues in addition to color.


## Canonical visual target: the Caldera moodboard

![Caldera moodboard](docs/design/caldera-moodboard.png)

`docs/design/caldera-moodboard.png` (generated with Codex during the original design exploration; the other three directions it explored are not Caldera) **is what Caldera should look like.** When this text and the image disagree, the image wins. What it specifies, and where each part stands:

| Element in the moodboard | Status |
|---|---|
| Top bar: segmented ember ring mark, wide-spaced CALDERA wordmark, `STRATA` label, workspace tabs (Workspace, Projects, Field, Vault, Climate), network/sound/clock | drawn (static) in `kernel/gfx/desktop.c`; no live clock or status |
| Geothermal wallpaper: dark basalt terrain with ember fissures; live version animates thermal field, pressure flow, strata texture over a ridged base | procedural still image (`kernel/gfx/wallpaper.c`); no animation, and far less photographic than the board |
| Windows with carved dark surfaces, uppercase wide titles, ember icons, ember focus: **Vault** (files as layers: Root / Projects / Research / Media / Archives, with provenance), **Field** (reader/browser with journal pages), **Climate** (light, motion, sound, privacy: "local only, no background telemetry") | static sample windows drawn; none is an application |
| Command dock (`COMMAND` + app tiles, ember underline for running apps) | drawn (static) |
| App icon system: basalt tiles with carved line-work and ember/mint cores; accessibility high-contrast variants; sizes 16-512 | a handful of small line icons only |
| Boot, installer and recovery screens (ring mark, progress bar, "Install Caldera", "Repair System / Restore from Backup / Reset to a Clean Installation") | not started |
| Cursor set (arrow, ring "working", I-beam, crosshair, hand, not-allowed, resize, move) and states (empty / loading / ready / error) | not started |
| Typography: a wide geometric display face for CALDERA and titles, a humanist sans for UI | the built-in 5x7 bitmap font stands in; real fonts not started |
| Palette: Obsidian #101214, Basalt #25292B, Ash #72777A, Caldera Ember #FF6A2A, Magma Gold #FFB14A, Mineral Mint #A9D7C5, Fumarole White #E9ECE8 | in use (`CAL_*` in `kernel/gfx/gfx.h`) |
| Principles: Heat, Pressure, Strata, Light; "Local only, no background telemetry" | guide all UI work |

The desktop currently drawn at boot is a *preview of this language, not a window system*; see `docs/ROADMAP.md` section 5.

## Standing directive: close the gap to the moodboard, incrementally
The owner asked that the visuals keep improving a little with every stretch of development until Caldera looks **as good as or better than the moodboard**. Working rules:
1. Every visual change is judged against `docs/design/caldera-moodboard.png`, side by side, not against the previous build.
2. Keep a screenshot per step in `docs/design/progress/` (`YYYY-MM-DD-desktop-vN.png`) taken with `tools/screenshot-arm64.sh` from a real QEMU boot, never a mock-up.
3. Pick the largest visible gap each time. Current gaps, roughly in order: photographic depth of the wallpaper (layers, glow, haze), real typography (a wide geometric display face and a humanist UI face), glass-like window surfaces and shadows, richer icons (basalt tiles with carved line-work and ember/mint cores), the boot / installer / recovery screens, the cursor set and the empty/loading/ready/error states, the top-bar status area, and finally motion (the "slow heat -> build -> release -> settle" animation).
4. Never fake it: sample content is labelled as preview until the feature exists.

### Progress log
- 2026-11-30, `progress/2026-11-30-step3-horizon-glow.png`: the wallpaper gained a smoldering horizon under the top bar (heat that thins over the first third of the screen, broken into clouds by the terrain noise, fissures glowing brighter inside it). Still far from the moodboard: there is no photographic lava landscape, no real fonts, no glass window surfaces or shadows, no real icons, and the boot, installer and recovery screens do not exist. Next largest gaps: window surfaces with soft shadows, then real fonts.
- 2026-11-30, `progress/2026-11-30-step4-window-shadows.png`: soft shadows under the three windows (stacked translucent layers, light from above). Subtle; glass blur, real fonts, real icons still missing.
- 2026-11-30, `progress/2026-11-30-step5-glass-sheen.png`: a faint glass sheen along the window title bars. Very subtle; the gap to the moodboard (photographic wallpaper, icons, fonts, boot screens) is unchanged in kind.
- 2026-11-30, `progress/2026-11-30-step6-status-cluster.png`: network (arches) and sound glyphs in the top bar, as in the moodboard's status cluster, still without the clock and with rough pixel edges. Biggest remaining gaps: real fonts, real icons, the photographic lava wallpaper, boot/installer/recovery screens.
- 2026-11-30, `progress/2026-11-30-step9-clock.png`: the top bar shows the real date and time from the kernel clock (RTC, or NTP when set), UTC, like the moodboard's clock but without a time zone.
- 2026-11-30, `progress/2026-11-30-step8-window-manager.png`: the windows now come from a real window-manager core and the preview drags CLIMATE over FIELD through it (stacking, ember focus ring, shadows overlapping). Still a scripted preview with no input device.
- 2026-11-30, `progress/2026-11-30-step7-dock-tiles.png`: the command-dock tiles are lit basalt (a vertical gradient, a top highlight, an ember glow under the active tile). Subtle at 800x600. Still missing: real fonts and icons, the photographic wallpaper, boot/installer/recovery screens, a real clock.
