# Profile format v1

Put a game profile at `profiles/<game-id>/profile.json`. The [v1 JSON Schema](../profiles/schema/profile-v1.schema.json) defines the fields accepted in authored profiles. Each profile must supply `schema_version` as the integer `1`, a nonblank `game_id`, and a nonempty `rom_sha256` list. Hash the original ROM file bytes, including any copier header. List the full 64-character hexadecimal SHA-256 for each tested revision.

Each item in the optional `scenes` list needs a nonblank `id`. A selector supplies both `wram_addr`, a zero-based WRAM offset from 0 through 131071, and `wram_value`, a byte from 0 through 255. The first matching selector wins. The first selectorless scene serves as a default if present. Omit a default to leave untuned scenes in stock 2D.

Each scene can specify `camera`, `light`, `layers` and `sprites`. Layer indices 0 through 3 refer to BG1 through BG4. Use lower-case `stock2d`, `flat` or `voxel` for render modes and a full 64-character hexadecimal graphics SHA-256 for each sprite `tile_hash`. The preview can fall back to stock when a frame uses unsupported rendering features. [Preview limits](m2-preview.md#preview-limits)

In the current HD preview, a sprite's `stock2d` mode retains the default billboard behavior. It does not composite that sprite's original stock pixels separately. A visible stock background selects the stock renderer for the whole frame.

Validate authored profiles with Python and the `jsonschema` package, called `python3-jsonschema` on Fedora.

```sh
python3 -I tools/profiles/validate.py profiles/your-game/profile.json
```

Replace `your-game` with the game's directory. The command accepts multiple paths and returns nonzero if any fails. Linux CI checks the generated M2 profiles and all `profiles/*/profile.json` files through the `profile_schema` CTest.

The validator requires UTF-8 JSON of at most 1 MiB with unique keys and finite numbers. Write integer fields as integer literals such as `1`. The runtime rejects decimal and exponent spellings such as `1.0` and `1e0` for these fields. Camera distance and sprite height scale must stay positive after conversion to single precision. The emulator keeps its own loader for compatibility, including case-insensitive modes, legacy short sprite tile IDs, and warnings for unknown keys or omitted scene IDs. The authoring validator requires canonical spelling and known keys.
