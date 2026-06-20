# Resources

Binary assets and the Win32 resource script.

| File | Purpose |
|------|---------|
| `app.manifest` | DPI awareness, OS compat, requested execution level |
| `steiger.rc`   | Embeds manifest, icon, and version info into the EXE |
| `steiger.ico`  | **Placeholder — add a 256×256 multi-resolution ICO before shipping.** |

The `.ico` is intentionally not committed in Phase 1 because we cannot generate
binary art here. The build will warn if missing; supply one by dropping
`steiger.ico` next to this file (any free icon editor — e.g. greenfish — can
produce a multi-res ICO).
