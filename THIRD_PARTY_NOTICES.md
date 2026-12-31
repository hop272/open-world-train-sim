# Third-party notices

Open World Train Sim is released under the Anti-Capitalist Software License v1.4.
See [LICENSE](LICENSE) and [CREDITS.md](CREDITS.md).

Some parts come from third parties and keep their own licences. Their
copyright notices are kept below.

## Liberation fonts

- `godot/ui/fonts/LiberationSans-Regular.ttf`
- `godot/ui/fonts/LiberationSans-Bold.ttf`

Liberation Sans, version 2.1.5. Licence: SIL Open Font License 1.1.
Copyright (c) 2010 Google Corporation. Copyright (c) 2012 Red Hat, Inc.
Liberation is a trademark of Red Hat, Inc. The full licence text is in
`godot/ui/fonts/OFL.txt`.

## Open World textures

All Open World surface textures, normal maps, roughness maps and foliage/grass alpha cards are our own work, except the ambientCG photo textures listed below. The world core generates them at load time; no other third-party texture packs, photo scans or GPL assets are used.

## Photo PBR textures for Godot Open World scenery

`godot/assets/openworld/textures/*.jpg` (33 files, 1K JPG: colour, OpenGL
normal and roughness for each set) come from ambientCG. Licence: CC0 1.0
Universal (public domain dedication), https://creativecommons.org/publicdomain/zero/1.0/ .
No attribution is required; the source is recorded here for traceability.
Downloaded from https://ambientcg.com/ with `https://ambientcg.com/get?file=<Name>_1K-JPG.zip`.

| Local name | ambientCG asset | Used for | Tile width in the game |
| --- | --- | --- | --- |
| `brick_{color,normal,rough}.jpg` | Bricks029 | red brick walls | 1.20 m (brick about 215 mm) |
| `stone_{color,normal,rough}.jpg` | Bricks075A | sandstone / rubble walls, walls and platforms | 1.80 m |
| `render_{color,normal,rough}.jpg` | Plaster001 | painted render (harl) walls, trims | 1.90 m |
| `slate_{color,normal,rough}.jpg` | RoofingTiles001 | slate roofs | 2.40 m |
| `tile_{color,normal,rough}.jpg` | RoofingTiles012A | clay tile roofs | 3.00 m |
| `asphalt_{color,normal,rough}.jpg` | Asphalt025A | road, street and yard asphalt | 2.00 m |
| `grass_{color,normal,rough}.jpg` | Grass001 | short grass ground | shader scales, 2.4 to 21 m |
| `meadow_{color,normal,rough}.jpg` | Grass003 | rough meadow ground | shader scales, 2.4 to 21 m |
| `soil_{color,normal,rough}.jpg` | Ground054 | bare soil and verges | shader scales, 2.4 to 21 m |
| `rock_{color,normal,rough}.jpg` | Rock023 | rock on steep slopes | shader scales, 2.4 to 21 m |
| `gravel_{color,normal,rough}.jpg` | Gravel022 | gravel and yards | shader scales, 2.4 to 21 m |

The game loads these at start (about 41 MB on disk, 1K each). If a file is
missing the material falls back to the generated procedural maps.
