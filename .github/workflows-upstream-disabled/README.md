# Upstream ET:Legacy workflows (disabled in the WolfTV fork)

GitHub only runs workflows from `.github/workflows/`. These upstream files
were moved here unchanged (`git mv`) so they never run in the WolfTV fork:
`build.yml` would fire on `v*` tags and its Friday schedule (schedules run on
the default branch, which is `wolffiles-tv` here), `ci.yml` targets `master`,
and the others build upstream docker images or publish snaps.

On upstream merges git's rename detection applies upstream edits to the files
in this folder. A workflow that upstream *adds* lands in `.github/workflows/`
and must be moved here as well.

The WolfTV build is `.github/workflows/wolftv-client.yml`.
