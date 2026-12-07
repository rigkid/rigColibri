# example-rigworks

`rigColibri` example with a model grounded in **RigWorks** (`NO CODE JUST DATA`) and live ECS
entity-creation tools.

```bash
cmake -S packs/rigColibri/examples/example-rigworks -B packs/rigColibri/examples/example-rigworks/build
cmake --build packs/rigColibri/examples/example-rigworks/build --target example-rigworks
./packs/rigColibri/examples/example-rigworks/build/bin/example-rigworks
```

## What the model can do

The Colibri panel starts with a RigWorks system prompt (schema ids, POD composition, canvas
coordinates) and tools wired directly to the live ECS and **rigProject**:

- Create entities live on the canvas: `rig_create_rect`, `rig_create_circle`, `rig_create_ellipse`,
  `rig_create_line`, `rig_create_polygon`, `rig_create_star`, `rig_create_ring`, `rig_create_group`
- Organize hierarchy: `rig_parent_entity`
- Inspect and tweak: `ecs_list_entities`, `ecs_inspect_entity`, `ecs_set_property` (asks Allow)
- Remove: `rig_delete_entity` (asks Allow)
- Export valid `.rig` JSON: `rig_export_document` (read-only), `rig_save_document` (asks Allow)

## Example prompts

- "Create a small house out of rectangles and a 3-sided polygon roof."
- "Build a solar system group with a golden sun and three orbiting planet circles."
- "List the entities in the scene, then move the star to the right."
- "Export the current scene as a .rig document."

## Preferences and troubleshooting

Open **File > Preferences > AI > rigColibri** to set the model folder, GPU devices, and
`Context Tokens` (raise to `8192` if multi-step tool chains truncate replies). If a model fails
to start, inspect `build/bin/data/colibri/home/logs/serve.log`.

## Smoke test

```bash
./packs/rigColibri/examples/example-rigworks/build/bin/example-rigworks --smoke
```

Verifies pack setup, entity creation + parenting, and `.rig` JSON serialization with `rig.*`
schema ids, then exits `0`.

