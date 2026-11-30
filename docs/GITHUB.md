# Using GitHub for Caldera

| Need | How |
|---|---|
| Version control | `main` is always buildable and tested; work happens on branches and pull requests (template in `.github/`). |
| Issue tracking | Issue forms: bug, feature, security (private reporting), driver request. Labels: `area:kernel`, `area:net`, `area:gui`, `area:shell`, `area:updates`, `area:docs`, `good first issue`. Milestones follow `MILESTONES.md`. |
| Marketing | GitHub Pages site from `site/` (landing page in Caldera's visual language; screenshots and release notes). |
| Wiki | Seed pages in `docs/wiki/` (copy into the repository's wiki once enabled): home, getting started, architecture tour, writing a program, FAQ. |
| CI | `.github/workflows/ci.yml` runs the host test suite; a boot test needs QEMU + edk2 and runs on macOS runners. |
| Releases and updates | tags `vX.Y.Z` trigger `release.yml` (see `docs/UPDATES.md`). |

**Published:** https://github.com/noktirnal42/caldera-os (public, Apache-2.0). Issues are enabled with forms, labels (`area:*`, `design-target`, `needs-verification`) and four milestones seeded from the roadmap order; `main` forbids force-pushes and deletion and requires linear history; the marketing site is deployed by `.github/workflows/pages.yml` to https://noktirnal42.github.io/caldera-os/ . The wiki is live with seeded pages (Home, Getting started, Architecture tour, Writing a program, Design target, Tether, Updates, FAQ); edit it on GitHub or push to `caldera-os.wiki.git`.
